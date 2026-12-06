/*++
    elish Wi-Fi diagnostics (Windows port, after v160).

    The QCA639x driver installs on the PCIe0 endpoint but stops with Code 10.
    This driver is the only one of ours running in Windows with MMIO access,
    so its poll thread also snapshots, read-only:

      - apps SMMU (0x15000000): sCR0, the global fault registers (sGFSR,
        sGFSYNR0-2, sGFAR: an unmatched stream with sCR0.USFCFG = 1 lands
        here, sGFSYNR1 holding the stream ID), the SMRs that match the PCIe0
        root (0x1c00) / endpoint (0x1c01) SIDs, their S2CRs, and for a
        translating S2CR its context bank's CBAR/SCTLR/FSR/FAR/FSYNR0;
      - PCIe0 (only while GDSC + cfg_ahb + slv_axi clocks are on, as the
        ACPI _STA checks): ELBI link status, root port command/bus numbers,
        endpoint command/BARs and its MSI capability (where Windows pointed
        the MSI writes).

    Values go to the device's Device Parameters key as ElishW* (read offline
    from WinPE); the first non-zero global fault is also kept sticky.
--*/

#include <internal.h>
#include <device.h>
#include <spb.h>

VOID ElishStatus(_In_ WDFDEVICE Device, _In_ PCWSTR Name, _In_ ULONG Value);

#define W_SMMU_BASE      0x15000000ULL
#define W_SMMU_SIZE      0x100000
#define W_PCIE_DBI       0x60000000ULL
#define W_PCIE_EP        0x60100000ULL
#define W_GCC_GDSCR      0x6b004
#define W_GCC_SLV_CBCR   0x6b014
#define W_GCC_CFG_CBCR   0x6b024
#define W_SID_ROOT       0x1c00u

typedef struct {
    PUCHAR Smmu;
    PUCHAR Dbi;
    PUCHAR Ep;
    ULONG  StickyDone;
} ELISH_WDIAG;

static ELISH_WDIAG gWdiag;

static ULONG
Rd(PUCHAR Base, ULONG Offset)
{
    return READ_REGISTER_ULONG((volatile ULONG *)(Base + Offset));
}

static PUCHAR
MapPage(ULONGLONG Physical, SIZE_T Size)
{
    PHYSICAL_ADDRESS pa;

    pa.QuadPart = (LONGLONG)Physical;
    return (PUCHAR)MmMapIoSpaceEx(pa, Size, PAGE_READWRITE | PAGE_NOCACHE);
}

VOID
ElishWifiDiagStart(VOID)
{
    RtlZeroMemory(&gWdiag, sizeof(gWdiag));
    gWdiag.Smmu = MapPage(W_SMMU_BASE, W_SMMU_SIZE);
    gWdiag.Dbi = MapPage(W_PCIE_DBI, 0x1000);
    gWdiag.Ep = MapPage(W_PCIE_EP, 0x1000);
}

VOID
ElishWifiDiagStop(VOID)
{
    if (gWdiag.Smmu != NULL) MmUnmapIoSpace(gWdiag.Smmu, W_SMMU_SIZE);
    if (gWdiag.Dbi != NULL) MmUnmapIoSpace(gWdiag.Dbi, 0x1000);
    if (gWdiag.Ep != NULL) MmUnmapIoSpace(gWdiag.Ep, 0x1000);
    RtlZeroMemory(&gWdiag, sizeof(gWdiag));
}

static VOID
SmmuSnapshot(WDFDEVICE Dev)
{
    PUCHAR s = gWdiag.Smmu;
    ULONG idr0, idr1, count, i, smr, mask, s2cr, cb, gfsr;
    ULONG pageShift, cbBase;
    ULONG found = 0;

    ElishStatus(Dev, L"ElishWSmmuCr0", Rd(s, 0x00));
    gfsr = Rd(s, 0x48);
    ElishStatus(Dev, L"ElishWGfsr", gfsr);
    ElishStatus(Dev, L"ElishWGfsynr0", Rd(s, 0x50));
    ElishStatus(Dev, L"ElishWGfsynr1", Rd(s, 0x54));
    ElishStatus(Dev, L"ElishWGfsynr2", Rd(s, 0x58));
    ElishStatus(Dev, L"ElishWGfarLo", Rd(s, 0x40));
    ElishStatus(Dev, L"ElishWGfarHi", Rd(s, 0x44));
    if (gfsr != 0 && !gWdiag.StickyDone)
    {
        gWdiag.StickyDone = 1;
        ElishStatus(Dev, L"ElishWFirstGfsr", gfsr);
        ElishStatus(Dev, L"ElishWFirstGfsynr1", Rd(s, 0x54));
        ElishStatus(Dev, L"ElishWFirstGfarLo", Rd(s, 0x40));
    }

    idr0 = Rd(s, 0x20);
    idr1 = Rd(s, 0x24);
    count = idr0 & 0xff;
    if (count > 128) count = 128;
    pageShift = (idr1 & 0x80000000u) ? 16 : 12;
    cbBase = (1u << (((idr1 >> 28) & 7) + 1)) << pageShift;

    // Up to two matches (root, endpoint): ElishWSmr0/1, ElishWS2cr0/1.
    for (i = 0; i < count && found < 2; i++)
    {
        smr = Rd(s, 0x800 + 4 * i);
        mask = (smr >> 16) & 0x7fff;
        if ((smr & 0x80000000u) == 0 ||
            (((smr ^ W_SID_ROOT) & ~mask & 0x7ffe) != 0))
        {
            continue;   // not 0x1c00 / 0x1c01
        }
        s2cr = Rd(s, 0xc00 + 4 * i);
        ElishStatus(Dev, found ? L"ElishWSmrIdx1" : L"ElishWSmrIdx0", i);
        ElishStatus(Dev, found ? L"ElishWSmr1" : L"ElishWSmr0", smr);
        ElishStatus(Dev, found ? L"ElishWS2cr1" : L"ElishWS2cr0", s2cr);
        if (((s2cr >> 16) & 3) == 0)    // translate: dump its context bank
        {
            cb = s2cr & 0xff;
            if (cbBase + ((cb + 1) << pageShift) <= W_SMMU_SIZE)
            {
                PUCHAR c = s + cbBase + (cb << pageShift);

                ElishStatus(Dev, L"ElishWCbar", Rd(s, (1u << pageShift) + 4 * cb));
                ElishStatus(Dev, L"ElishWCbSctlr", Rd(c, 0x00));
                ElishStatus(Dev, L"ElishWCbFsr", Rd(c, 0x58));
                ElishStatus(Dev, L"ElishWCbFarLo", Rd(c, 0x60));
                ElishStatus(Dev, L"ElishWCbFarHi", Rd(c, 0x64));
                ElishStatus(Dev, L"ElishWCbFsynr0", Rd(c, 0x68));
            }
        }
        found++;
    }
    ElishStatus(Dev, L"ElishWSmrFound", found);
}

static VOID
PcieSnapshot(WDFDEVICE Dev, PUCHAR Gcc)
{
    ULONG link, cap, guard;

    if (Gcc == NULL ||
        (Rd(Gcc, W_GCC_GDSCR) & 0x80000000u) == 0 ||
        (Rd(Gcc, W_GCC_SLV_CBCR) & 0x80000000u) != 0 ||
        (Rd(Gcc, W_GCC_CFG_CBCR) & 0x80000000u) != 0)
    {
        ElishStatus(Dev, L"ElishWPcieOn", 0);
        return;
    }
    ElishStatus(Dev, L"ElishWPcieOn", 1);
    link = Rd(gWdiag.Dbi, 0xf28);
    ElishStatus(Dev, L"ElishWElbi", link);
    ElishStatus(Dev, L"ElishWRcCmd", Rd(gWdiag.Dbi, 0x04));
    ElishStatus(Dev, L"ElishWRcBus", Rd(gWdiag.Dbi, 0x18));
    ElishStatus(Dev, L"ElishWRcMemWin", Rd(gWdiag.Dbi, 0x20));
    ElishStatus(Dev, L"ElishWRcLnk", Rd(gWdiag.Dbi, 0x80));
    if ((link & 0x400) == 0)
    {
        return;
    }
    ElishStatus(Dev, L"ElishWEpId", Rd(gWdiag.Ep, 0x00));
    ElishStatus(Dev, L"ElishWEpCmd", Rd(gWdiag.Ep, 0x04));
    ElishStatus(Dev, L"ElishWEpBar0", Rd(gWdiag.Ep, 0x10));
    ElishStatus(Dev, L"ElishWEpBar1", Rd(gWdiag.Ep, 0x14));

    // MSI capability (ID 5): control, address lo/hi, data.
    cap = Rd(gWdiag.Ep, 0x34) & 0xfc;
    for (guard = 0; cap >= 0x40 && cap < 0x100 && guard < 16; guard++)
    {
        ULONG hdr = Rd(gWdiag.Ep, cap);

        if ((hdr & 0xff) == 0x05)
        {
            ElishStatus(Dev, L"ElishWMsiCtl", hdr);
            ElishStatus(Dev, L"ElishWMsiAddrLo", Rd(gWdiag.Ep, cap + 4));
            ElishStatus(Dev, L"ElishWMsiAddrHi", Rd(gWdiag.Ep, cap + 8));
            ElishStatus(Dev, L"ElishWMsiData", Rd(gWdiag.Ep, cap + 12));
            break;
        }
        cap = (hdr >> 8) & 0xfc;
    }
}

VOID
ElishWifiDiagSnapshot(WDFDEVICE Dev, PVOID GccMap, ULONG Count)
{
    ElishStatus(Dev, L"ElishWCount", Count);
    if (gWdiag.Smmu != NULL)
    {
        SmmuSnapshot(Dev);
    }
    if (gWdiag.Dbi != NULL && gWdiag.Ep != NULL)
    {
        PcieSnapshot(Dev, (PUCHAR)GccMap);
    }
}
