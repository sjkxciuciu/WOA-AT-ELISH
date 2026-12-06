// elish: minimal SM8250 power engine plugin.  It binds to ACPI\QCOM2519 under the
// qcpep service in place of Qualcomm's SC8180X build.  This first version only
// registers with PoFx and claims nothing: no device, no processor, no ACPI method.
// Hardware services come after this is shown to boot.
//
// Screen bars (framebuffer left on by UEFI) show progress, one row per counter:
//   row 0  DriverEntry            row 1  EvtDeviceAdd
//   row 2  PoFxRegisterPluginEx succeeded
//   row 3  it failed; the status is in the strip at y = 2500
//   row 4  device notifications   row 5  ACPI notifications
// Screen position = row + 1.  Bars wrap at the right edge of the screen.
//
// Every device offered in a prepare notification goes to \SystemRoot\elish-pep.log,
// rewritten by a thread once the file system is up, with counts per notification.
//
// During EvtDeviceAdd, before PnP starts the SMMU driver, the GPU CX GDSC and the clocks
// the Adreno SMMU needs are turned on and stay on (Linux sm8250.dtsi adreno_smmu: AHB,
// memnoc, snoc dvm, CX GDSC).  The GX rail is left to the GMU: the GPU0 PEP table has no
// vote for it.  Each access is announced in the log, written out once the disk is up.
// The Adreno SMMU probe of v0.8-v0.11 (ID, stream match and context bank registers, an
// SMR write test) is compiled out (ELISH_SMMU_PROBE): with qcsmmu installing, its first
// read reset the tablet.  Instead the log thread copies the breadcrumb page the patched
// qcsmmu fills (CRUMB_PAGE) into the log every 2 s for the first 15 minutes, and ends
// each write with the pass number and the page as it is at that moment.
//
// Two minutes after boot the log thread tries once to bring the GMU up (gmu_run.c), but
// only if the install job placed \SystemRoot\elish-a650-gmu.bin: with no firmware file
// it logs that and does nothing, so the same driver is safe either way.
#include <ntddk.h>
#include <wdf.h>
#include <pepfx.h>

#include "gmu_run.h"

NTSYSAPI NTSTATUS NTAPI ZwFlushBuffersFile(HANDLE File, PIO_STATUS_BLOCK Io);

#define FB_BASE     0x9C000000ull
#define FB_SIZE     0xFA0000u
#define FB_STRIDE   6400u
#define FB_WIDTH    1600u
#define LOG_SIZE    0x10000u
#define LOG_TAG     'lpeE'
#define LOG_FAST    450         // one every 2 s for the first 15 minutes (qcsmmu installs late)
#define LOG_PASSES  20          // then one every 30 s: the last write is 25 minutes after boot
#define NOTIFY_IDS  0x40u
// Unused tail of the display carve-out (0x9C000000 + 0x2400000; the framebuffer ends at
// +0xFA0000).  work\kona-signed\smmu-crumb fills it: magic 'CRMB', last bar id, bar count,
// last register access, its value, access count.
#define CRUMB_PAGE  0x9E000000ull
#define CRUMB_MAGIC 0x424D5243u
#define CRUMB_WORDS 6u
#define ELISH_SMMU_PROBE 0
// v0.36 (2026-11-21): 45 -> 5.  The GMU run only needs \SystemRoot readable (it loads
// elish-a650-gmu.bin), which pass 0 at 30 s already proves; the ~2 minutes were kept from the old
// 30 s-per-pass log.  DWM starts ~20 s after the KMD and rendered nothing (or slowly on the CPU)
// until the A650 attached.  Pass 5 = 30 s + 4 x 2 s = ~38 s after the PEP starts.
#define GMU_RUN_PASS 5          // ~38 s in: 30 s, then 2 s a pass
// v0.37 (2026-12-06) Wi-Fi W13: vote the QCA6390 RF supplies to the Linux voltages, HPM.
#define ELISH_WLAN_VREG_VOTE 1

// Linux gcc-sm8250.c and gpucc-sm8250.c.
#define GCC_GPU_PAGE        0x171000ull
#define GCC_GPU_CFG_AHB     0x004u
#define GCC_GPU_MEMNOC_GFX  0x00Cu
#define GCC_GPU_SNOC_DVM    0x018u
#define GCC_DDRSS_GPU_AXI   0x154u      // gcc_ddrss_gpu_axi_clk, 0x71154: GPU/GMU -> DDR (v0.27)
#define CBCR_ENABLE         (1u << 0)
#define CBCR_CLK_OFF        (1u << 31)
#define GPUCC_BASE          0x03D90000ull
#define GPUCC_SIZE          0x9000u
#define GPU_CX_GDSCR        0x106Cu
#define GPU_CX_GDS_HW_CTRL  0x1540u
#define GDSC_INIT_MASK      0xFFF006u   // wait fields, HW_CONTROL, SW_OVERRIDE
#define GDSC_INIT_VALUE     0x282000u   // Linux defaults: rest 2, few 8, clk dis 2
#define GDSC_SW_COLLAPSE    (1u << 0)
#define GDSC_PWR_ON         (1u << 31)
#define GPU_CC_CXO_CBCR     0x109Cu
#define GPU_CC_SMMU_VOTE    0x5000u
#define GPU_CC_CX_GMU_CBCR  0x1098u
#define GPU_CC_GMU_RCG_CMD  0x1120u
#define GPU_CC_GMU_RCG_CFG  0x1124u
#define CX_GMU_WAKE_SLEEP   0xFF0u      // Linux gpucc probe
#define GMU_BASE            0x03D6A000ull
#define GMU_SIZE            0x30000u
// Linux a6xx_gmu.xml offsets are in dwords.
#define GMU_CM3_SYSRESET    (0x5000u << 2)
#define GMU_CM3_CFG         (0x502Du << 2)
#define GMU_COUNTER_L       (0x5088u << 2)
#define GMU_HFI_CTRL_STATUS (0x5180u << 2)
#define GMU_HFI_VERSION     (0x5181u << 2)
// Adreno SMMU (MMU1 in the DSDT, kept hidden from PnP).  MMU-500 global space 0.
#define GPU_SMMU_BASE       0x03DA0000ull
#define SMMU_SCR0           0x000u
#define SMMU_SIDR0          0x020u
#define SMMU_SIDR1          0x024u
#define SMMU_SIDR2          0x028u
#define SMMU_SIDR7          0x03Cu
#define SMMU_SGFSR          0x048u
#define SMMU_SIZE           0x10000u    // DSDT MMU1 _CRS length
#define SMMU_SMR(n)         (0x800u + 4 * (n))
#define SMMU_S2CR(n)        (0xC00u + 4 * (n))
#define SMMU_CBAR(n)        (0x1000u + 4 * (n))     // global space 1
#define SMMU_CBA2R(n)       (0x1800u + 4 * (n))
#define SMMU_CB_SCTLR       0x000u
#define SMMU_CB_TTBR0_LO    0x020u
#define SMMU_CB_CONTEXTIDR  0x034u
#define SMMU_CB_FSR         0x058u
#define SMMU_MAX_SMR        16u
#define SMMU_MAX_CB         8u
#define SMMU_PROBE_PASS     3           // 2 minutes after boot, the desktop is up by then

static CHAR *g_log;
static CHAR *g_copy;
static BOOLEAN g_fileReady;           // set by the log thread, after its first delay
static ULONG g_logUsed;
static KSPIN_LOCK g_logLock;
static volatile ULONG g_dpmCount[NOTIFY_IDS];
static volatile ULONG g_acpiCount[NOTIFY_IDS];
static volatile UCHAR *g_fb;
static volatile ULONG g_bars[8];     // diagnostic only, a lost count is harmless
static PEP_KERNEL_INFORMATION g_kernel;
static volatile ULONG *g_crumb;
static ULONG g_pass;                 // log thread pass, for the log trailer
static BOOLEAN g_registered;         // PnP adds devices one at a time

// Notifications can arrive at any IRQL: touch memory only.
static VOID Fill(ULONG x, ULONG y, ULONG w, ULONG h, ULONG color)
{
    volatile UCHAR *line;
    ULONG i, j;

    if (g_fb == NULL) {
        return;
    }
    line = g_fb + (SIZE_T)y * FB_STRIDE + (SIZE_T)x * 4;
    for (j = 0; j < h; j++) {
        for (i = 0; i < w; i++) {
            *(volatile ULONG *)(line + (SIZE_T)i * 4) = color;
        }
        line += FB_STRIDE;
    }
}

static VOID Bar(ULONG row)
{
    ULONG n = g_bars[row]++;

    n %= (FB_WIDTH - 40) / 40;
    Fill(40 * n + 40, 200 + 120 * row, 36, 90, 0xFF00FF00);
}

// Most significant bit on the left; 1 = white / green by nibble, 0 = dark grey.
static VOID Strip(ULONG y, ULONG value)
{
    ULONG i;

    for (i = 0; i < 32; i++) {
        ULONG bit = 31 - i;
        ULONG color = 0xFF303030;

        if ((value >> bit) & 1) {
            color = (bit & 4) ? 0xFFFFFFFF : 0xFF00FF00;
        }
        Fill(40 * (i + 1), y, 36, 16, color);
    }
}

static ULONG AppendText(CHAR *to, ULONG used, ULONG size, const CHAR *text)
{
    while (*text != 0 && used < size) {
        to[used++] = *text++;
    }
    return used;
}

static ULONG AppendHex(CHAR *to, ULONG used, ULONG size, ULONG value)
{
    INT bit;

    for (bit = 28; bit >= 0 && used < size; bit -= 4) {
        to[used++] = "0123456789abcdef"[(value >> bit) & 0xF];
    }
    return used;
}

// Prepare notifications arrive at PASSIVE_LEVEL.  Non-ASCII becomes '?'.
static VOID LogName(const CHAR *kind, PCUNICODE_STRING name)
{
    KIRQL irql;
    ULONG i, used;

    if (g_log == NULL || name == NULL || name->Buffer == NULL) {
        return;
    }
    KeAcquireSpinLock(&g_logLock, &irql);
    used = AppendText(g_log, g_logUsed, LOG_SIZE, kind);
    for (i = 0; i < name->Length / sizeof(WCHAR) && used < LOG_SIZE; i++) {
        WCHAR c = name->Buffer[i];

        g_log[used++] = (c >= 0x20 && c < 0x7F) ? (CHAR)c : '?';
    }
    used = AppendText(g_log, used, LOG_SIZE, "\r\n");
    g_logUsed = used;
    KeReleaseSpinLock(&g_logLock, irql);
}

// PoFx bugchecks (0xA0/0x605) when a plugin answers FALSE to a mandatory notification,
// PEP_DPM_PREPARE_DEVICE first of all: FALSE means "not handled", refusing a device is
// TRUE with DeviceAccepted = FALSE.  No device is claimed, so the others carry no work.
static BOOLEAN AcceptDevice(ULONG Notification, PVOID Data)
{
    Bar(4);
    g_dpmCount[Notification % NOTIFY_IDS]++;
    if (Notification == PEP_DPM_PREPARE_DEVICE) {
        LogName("DPM ", ((PPEP_PREPARE_DEVICE)Data)->DeviceId);
        ((PPEP_PREPARE_DEVICE)Data)->DeviceAccepted = FALSE;
    }
    return TRUE;
}

static BOOLEAN AcceptAcpi(ULONG Notification, PVOID Data)
{
    Bar(5);
    g_acpiCount[Notification % NOTIFY_IDS]++;
    if (Notification == PEP_NOTIFY_ACPI_PREPARE_DEVICE) {
        LogName("ACPI ", ((PPEP_ACPI_PREPARE_DEVICE)Data)->AcpiDeviceName);
        ((PPEP_ACPI_PREPARE_DEVICE)Data)->DeviceAccepted = FALSE;
        return TRUE;
    }
    return Notification == PEP_NOTIFY_ACPI_ABANDON_DEVICE;
}

static ULONG AppendCounts(CHAR *to, ULONG used, ULONG size, const CHAR *kind,
                          volatile ULONG *counts)
{
    ULONG i;

    for (i = 0; i < NOTIFY_IDS; i++) {
        if (counts[i] != 0) {
            used = AppendText(to, used, size, kind);
            used = AppendHex(to, used, size, i);
            used = AppendText(to, used, size, " = ");
            used = AppendHex(to, used, size, counts[i]);
            used = AppendText(to, used, size, "\r\n");
        }
    }
    return used;
}

static VOID LogValue(const CHAR *name, ULONG value)
{
    KIRQL irql;
    ULONG used;

    KeAcquireSpinLock(&g_logLock, &irql);
    used = AppendText(g_log, g_logUsed, LOG_SIZE, name);
    used = AppendText(g_log, used, LOG_SIZE, " = ");
    used = AppendHex(g_log, used, LOG_SIZE, value);
    used = AppendText(g_log, used, LOG_SIZE, "\r\n");
    g_logUsed = used;
    KeReleaseSpinLock(&g_logLock, irql);
}

static ULONG RscRead(volatile UCHAR *rsc, ULONG reg)
{
    return READ_REGISTER_ULONG((volatile ULONG *)(rsc + reg));
}

static VOID RscWrite(volatile UCHAR *rsc, ULONG reg, ULONG value)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(rsc + reg), value);
}

#if ELISH_WLAN_VREG_VOTE
// v0.37 Wi-Fi W13: the QCA6390 RF supplies (Linux sm8250-xiaomi-elish-common.dtsi
// qca6390-pmu: vddio s4a 1.8 V, vddrfa1p9 s5a 1.9 V, vddaon/rfa0p95 s6a 0.95 V,
// vddrfa1p3 s8c 1.35 V, all regulator-initial-mode HPM).  Nobody votes them under
// Windows; Android/Linux do.  One AMC request per rail on apps_rsc drv-2 (the path the
// v0.3 gfx.lvl vote proved): voltage (mV) = the Linux minimum, enable 1, mode 7 (PMIC5
// SMPS PWM = HPM).  RPMh aggregates with max over all masters, so a vote can only raise
// a rail to the Linux value or keep it where it is.  Addresses from this tablet's cmd-db
// (outputs/acpi-reference/elish-cmddb.bin): smpa4 0x40000, smpa5 0x40100, smpa6 0x40200,
// smpc8 0x40400.  Linux rpmh-rsc.c register layout (v2 RSC, tcs offset 0xD00).
#define APPS_RSC_DRV2       0x18220000ull
#define APPS_RSC_SIZE       0x2000u
#define RSC_DRV_ID          0x000u
#define TCS_BASE            0xD00u
#define TCS_STRIDE          0x2A0u
#define TCS_IRQ_CLEAR       0x008u
#define TCS_WAIT_FOR_CMPL   0x010u
#define TCS_CONTROL         0x014u
#define TCS_STATUS          0x018u
#define TCS_CMD_ENABLE      0x01Cu
#define TCS_CMD_MSGID       0x030u
#define TCS_CMD_ADDR        0x034u
#define TCS_CMD_DATA        0x038u
#define TCS_CMD_STATUS      0x03Cu
#define TCS_CMD_STRIDE      0x014u
#define CMD_MSGID_LEN       8u
#define CMD_MSGID_RESP_REQ  (1u << 8)
#define CMD_MSGID_WRITE     (1u << 16)
#define CMD_STATUS_COMPL    (1u << 16)
#define TCS_AMC_ENABLE      (1u << 16)
#define TCS_AMC_TRIGGER     (1u << 24)
#define VRM_VOLTAGE         0x0u
#define VRM_ENABLE          0x4u
#define VRM_MODE            0x8u
#define VRM_MODE_HPM        7u

static ULONG TcsReg(ULONG tcs, ULONG reg)
{
    return TCS_BASE + tcs * TCS_STRIDE + reg;
}

// One AMC request on TCS 0: three writes to one VRM resource, each waiting for completion.
static BOOLEAN VoteVrm(volatile UCHAR *rsc, const CHAR *name, ULONG addr, ULONG mv)
{
    static const ULONG offs[3] = { VRM_VOLTAGE, VRM_ENABLE, VRM_MODE };
    ULONG data[3], i, ctl, done = 0, polls;

    data[0] = mv;
    data[1] = 1;
    data[2] = VRM_MODE_HPM;
    if (RscRead(rsc, TcsReg(0, TCS_STATUS)) == 0 || RscRead(rsc, TcsReg(0, TCS_CMD_ENABLE)) != 0) {
        LogValue(name, 0xBAD0BAD0u);
        return FALSE;
    }
    for (i = 0; i < 3; i++) {
        RscWrite(rsc, TcsReg(0, TCS_CMD_MSGID + i * TCS_CMD_STRIDE),
                 CMD_MSGID_LEN | CMD_MSGID_RESP_REQ | CMD_MSGID_WRITE);
        RscWrite(rsc, TcsReg(0, TCS_CMD_ADDR + i * TCS_CMD_STRIDE), addr + offs[i]);
        RscWrite(rsc, TcsReg(0, TCS_CMD_DATA + i * TCS_CMD_STRIDE), data[i]);
    }
    RscWrite(rsc, TcsReg(0, TCS_WAIT_FOR_CMPL), 0x7u);
    RscWrite(rsc, TcsReg(0, TCS_CMD_ENABLE), 0x7u);
    ctl = RscRead(rsc, TcsReg(0, TCS_CONTROL)) & ~(TCS_AMC_TRIGGER | TCS_AMC_ENABLE);
    RscWrite(rsc, TcsReg(0, TCS_CONTROL), ctl);
    RscWrite(rsc, TcsReg(0, TCS_CONTROL), TCS_AMC_ENABLE);
    RscWrite(rsc, TcsReg(0, TCS_CONTROL), TCS_AMC_ENABLE | TCS_AMC_TRIGGER);
    for (polls = 0; polls < 1000 && done != 0x7u; polls++) {
        for (i = 0; i < 3; i++) {
            if (RscRead(rsc, TcsReg(0, TCS_CMD_STATUS + i * TCS_CMD_STRIDE)) & CMD_STATUS_COMPL) {
                done |= 1u << i;
            }
        }
        if (done != 0x7u) {
            KeStallExecutionProcessor(10);
        }
    }
    LogValue(name, RscRead(rsc, TcsReg(0, TCS_CMD_STATUS + 2 * TCS_CMD_STRIDE)));
    LogValue("  polls", polls);
    // Release the TCS the way Linux tcs_tx_done / __tcs_set_trigger(false) do.
    RscWrite(rsc, TcsReg(0, TCS_CMD_ENABLE), 0);
    RscWrite(rsc, TcsReg(0, TCS_WAIT_FOR_CMPL), 0);
    RscWrite(rsc, TCS_BASE + TCS_IRQ_CLEAR, 1u);
    RscWrite(rsc, TcsReg(0, TCS_CONTROL), 0);
    return done == 0x7u;
}

static VOID VoteWlanRails(VOID)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *rsc;
    ULONG id;

    pa.QuadPart = (LONGLONG)APPS_RSC_DRV2;
    rsc = MmMapIoSpaceEx(pa, APPS_RSC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (rsc == NULL) {
        LogValue("wlan vreg: map failed", 0);
        return;
    }
    id = RscRead(rsc, RSC_DRV_ID);
    LogValue("wlan vreg: rsc id", id);
    LogValue("wlan vreg: tcs0 status", RscRead(rsc, TcsReg(0, TCS_STATUS)));
    if (((id >> 16) & 0xFFu) != 2u) {
        LogValue("wlan vreg: not RSC v2, no vote", 0);
    } else {
        (VOID)VoteVrm(rsc, "vote smpa4 1800", 0x40000u, 1800);
        (VOID)VoteVrm(rsc, "vote smpa6 950", 0x40200u, 950);
        (VOID)VoteVrm(rsc, "vote smpc8 1350", 0x40400u, 1350);
        (VOID)VoteVrm(rsc, "vote smpa5 1900", 0x40100u, 1900);
    }
    MmUnmapIoSpace((PVOID)rsc, APPS_RSC_SIZE);
}
#endif

// The file does not exist yet on the first passes: the boot volume mounts later.
// v0.12c reopened, wrote and flushed the file every 2 s and no write landed after pass 3,
// so the file is now opened once (write-through, shared) and rewritten in place; a failed
// write drops the handle and the next pass reopens it.  Failures show in the trailer.
static HANDLE g_file;
static ULONG g_writeFails;
static NTSTATUS g_lastFail;

static VOID WriteLog(CHAR *copy)
{
    static const UNICODE_STRING path =
        RTL_CONSTANT_STRING(L"\\SystemRoot\\elish-pep.log");
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    FILE_END_OF_FILE_INFORMATION eof;
    LARGE_INTEGER at;
    NTSTATUS status;
    KIRQL irql;
    ULONG used;

    if (!g_fileReady) {
        return;
    }
    KeAcquireSpinLock(&g_logLock, &irql);
    used = g_logUsed;
    RtlCopyMemory(copy, g_log, used);
    KeReleaseSpinLock(&g_logLock, irql);
    used = AppendCounts(copy, used, 2 * LOG_SIZE, "count DPM ", g_dpmCount);
    used = AppendCounts(copy, used, 2 * LOG_SIZE, "count ACPI ", g_acpiCount);
    // Trailer, rewritten every pass: how far the log thread got, and the crumb page now.
    used = AppendText(copy, used, 2 * LOG_SIZE, "last pass = ");
    used = AppendHex(copy, used, 2 * LOG_SIZE, g_pass);
    used = AppendText(copy, used, 2 * LOG_SIZE, "\r\ncrumb now =");
    if (g_crumb != NULL) {
        ULONG i;

        for (i = 0; i < CRUMB_WORDS; i++) {
            used = AppendText(copy, used, 2 * LOG_SIZE, " ");
            used = AppendHex(copy, used, 2 * LOG_SIZE, READ_REGISTER_ULONG(&g_crumb[i]));
        }
    }
    used = AppendText(copy, used, 2 * LOG_SIZE, "\r\nwrite fails = ");
    used = AppendHex(copy, used, 2 * LOG_SIZE, g_writeFails);
    used = AppendText(copy, used, 2 * LOG_SIZE, ", last status = ");
    used = AppendHex(copy, used, 2 * LOG_SIZE, (ULONG)g_lastFail);
    used = AppendText(copy, used, 2 * LOG_SIZE, "\r\n");

    if (g_file == NULL) {
        InitializeObjectAttributes(&attributes, (PUNICODE_STRING)&path,
                                   OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
        status = ZwCreateFile(&g_file, GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
                              FILE_ATTRIBUTE_NORMAL,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              FILE_OVERWRITE_IF,
                              FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE |
                                  FILE_WRITE_THROUGH,
                              NULL, 0);
        if (!NT_SUCCESS(status)) {
            g_file = NULL;
            g_writeFails++;
            g_lastFail = status;
            return;
        }
    }
    at.QuadPart = 0;
    status = ZwWriteFile(g_file, NULL, NULL, NULL, &io, copy, used, &at, NULL);
    if (NT_SUCCESS(status)) {
        eof.EndOfFile.QuadPart = used;
        status = ZwSetInformationFile(g_file, &io, &eof, sizeof(eof),
                                      FileEndOfFileInformation);
    }
    if (!NT_SUCCESS(status)) {
        ZwClose(g_file);
        g_file = NULL;
        g_writeFails++;
        g_lastFail = status;
    }
}

// A second, tiny file for the GMU bring-up lines only.  v0.21 showed the SoC resets
// within about 50-100 ms of the HFI poke, and rewriting the 7 KB main log after every
// line got exactly one line out in that window.  This file is append-only: each line is
// one small write at the end, so many more of them land before the reset.
#define GMU_LOG_SIZE 0x10000u   // v0.30: v0.28 filled 0x2000
static CHAR *g_gmuLog;
static ULONG g_gmuUsed;
static ULONG g_gmuWritten;
static HANDLE g_gmuFile;

static VOID GmuWriteLog(VOID)
{
    static const UNICODE_STRING path =
        RTL_CONSTANT_STRING(L"\\SystemRoot\\elish-gmu.log");
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER at;
    NTSTATUS status;

    if (!g_fileReady || g_gmuLog == NULL || g_gmuUsed <= g_gmuWritten) {
        return;
    }
    if (g_gmuFile == NULL) {
        InitializeObjectAttributes(&attributes, (PUNICODE_STRING)&path,
                                   OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
        status = ZwCreateFile(&g_gmuFile, GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
                              FILE_ATTRIBUTE_NORMAL,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              FILE_OVERWRITE_IF,
                              FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE |
                                  FILE_WRITE_THROUGH,
                              NULL, 0);
        if (!NT_SUCCESS(status)) {
            g_gmuFile = NULL;
            return;
        }
        g_gmuWritten = 0;
    }
    at.QuadPart = g_gmuWritten;
    status = ZwWriteFile(g_gmuFile, NULL, NULL, NULL, &io, g_gmuLog + g_gmuWritten,
                         g_gmuUsed - g_gmuWritten, &at, NULL);
    if (NT_SUCCESS(status)) {
        g_gmuWritten = g_gmuUsed;
    } else {
        ZwClose(g_gmuFile);
        g_gmuFile = NULL;
    }
}

static ULONG TracedRead(const CHAR *name, volatile UCHAR *base, ULONG reg)
{
    ULONG value;

    LogValue("about to read", reg);
    WriteLog(g_copy);
    value = RscRead(base, reg);
    LogValue(name, value);
    return value;
}

// Linux gdsc_init and gdsc_enable for gpu_cx_gdsc.  Status comes from gds_hw_ctrl.
static BOOLEAN EnableGpuCx(volatile UCHAR *gpucc)
{
    ULONG value, wait, status = 0;

    value = TracedRead("cx gdscr before", gpucc, GPU_CX_GDSCR);
    if ((value & GDSC_SW_COLLAPSE) == 0) {
        LogValue("cx gdsc not collapsed, left alone", value);
        return FALSE;
    }
    value = (value & ~GDSC_INIT_MASK) | GDSC_INIT_VALUE;
    LogValue("cx gdscr init", value);
    WriteLog(g_copy);
    RscWrite(gpucc, GPU_CX_GDSCR, value);
    value = RscRead(gpucc, GPU_CX_GDSCR) & ~GDSC_SW_COLLAPSE;
    LogValue("cx gdscr on", value);
    WriteLog(g_copy);
    RscWrite(gpucc, GPU_CX_GDSCR, value);
    KeStallExecutionProcessor(1);
    for (wait = 0; wait < 150; wait++) {
        status = RscRead(gpucc, GPU_CX_GDS_HW_CTRL);
        if ((status & GDSC_PWR_ON) != 0) {
            break;
        }
        KeStallExecutionProcessor(10);
    }
    LogValue("cx gds status", status);
    LogValue("cx gds polls", wait);
    LogValue("cx power on", (status & GDSC_PWR_ON) != 0);
    return (status & GDSC_PWR_ON) != 0;
}

static BOOLEAN EnableBranch(volatile UCHAR *gpucc, const CHAR *name, ULONG reg, ULONG set)
{
    ULONG value, wait;

    value = TracedRead(name, gpucc, reg) | set | CBCR_ENABLE;
    LogValue("write", value & ~CBCR_CLK_OFF);
    WriteLog(g_copy);
    RscWrite(gpucc, reg, value & ~CBCR_CLK_OFF);
    for (wait = 0; wait < 150; wait++) {
        value = RscRead(gpucc, reg);
        if ((value & CBCR_CLK_OFF) == 0) {
            break;
        }
        KeStallExecutionProcessor(10);
    }
    LogValue("branch after", value);
    return (value & CBCR_CLK_OFF) == 0;
}

// The RCG is left at the source the hardware gives it.  The counter is read twice: it
// advances only if the GMU block really has power and a clock.
static VOID ProbeGmu(volatile UCHAR *gpucc)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *gmu;

    (VOID)TracedRead("gmu rcg cmd", gpucc, GPU_CC_GMU_RCG_CMD);
    (VOID)TracedRead("gmu rcg cfg", gpucc, GPU_CC_GMU_RCG_CFG);
    if (!EnableBranch(gpucc, "cxo cbcr", GPU_CC_CXO_CBCR, 0) ||
        !EnableBranch(gpucc, "cx gmu cbcr", GPU_CC_CX_GMU_CBCR, CX_GMU_WAKE_SLEEP)) {
        LogValue("gmu clock stayed off, gmu not read", 0);
        return;
    }
    pa.QuadPart = (LONGLONG)GMU_BASE;
    gmu = MmMapIoSpaceEx(pa, GMU_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (gmu == NULL) {
        LogValue("gmu map failed", 0);
        return;
    }
    (VOID)TracedRead("gmu cm3 sysreset", gmu, GMU_CM3_SYSRESET);
    (VOID)TracedRead("gmu cm3 cfg", gmu, GMU_CM3_CFG);
    (VOID)TracedRead("gmu hfi ctrl status", gmu, GMU_HFI_CTRL_STATUS);
    (VOID)TracedRead("gmu hfi version", gmu, GMU_HFI_VERSION);
    (VOID)TracedRead("gmu counter 1", gmu, GMU_COUNTER_L);
    (VOID)TracedRead("gmu counter 2", gmu, GMU_COUNTER_L);
    MmUnmapIoSpace((PVOID)gmu, GMU_SIZE);
}

static VOID ProbeGpuClockController(VOID)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *gcc, *gpucc;
    ULONG value, wait;

    pa.QuadPart = (LONGLONG)GCC_GPU_PAGE;
    gcc = MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = (LONGLONG)GPUCC_BASE;
    gpucc = MmMapIoSpaceEx(pa, GPUCC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (gcc == NULL || gpucc == NULL) {
        LogValue("gpu map failed", 0);
        goto out;
    }
    value = TracedRead("gcc gpu cfg ahb", gcc, GCC_GPU_CFG_AHB);
    if ((value & CBCR_ENABLE) == 0) {
        LogValue("enable ahb", value);
        WriteLog(g_copy);
        RscWrite(gcc, GCC_GPU_CFG_AHB, value | CBCR_ENABLE);
    }
    for (wait = 0; wait < 150; wait++) {
        value = RscRead(gcc, GCC_GPU_CFG_AHB);
        if ((value & CBCR_CLK_OFF) == 0) {
            break;
        }
        KeStallExecutionProcessor(10);
    }
    LogValue("gcc gpu cfg ahb after", value);
    if ((value & CBCR_CLK_OFF) != 0) {
        LogValue("ahb clock stayed off, gpucc not read", value);
        goto out;
    }
    (VOID)TracedRead("gpucc ahb cbcr", gpucc, 0x1078);
    (VOID)TracedRead("gpucc cx gmu cbcr", gpucc, 0x1098);
    (VOID)TracedRead("gpucc cx gdscr", gpucc, 0x106C);
    (VOID)TracedRead("gpucc cx gds hw ctrl", gpucc, 0x1540);
    (VOID)TracedRead("gpucc gx gdscr", gpucc, 0x100C);
    (VOID)TracedRead("gpucc gx cfg gdscr", gpucc, 0x1010);
    if (EnableGpuCx(gpucc)) {
        ProbeGmu(gpucc);
        (VOID)EnableBranch(gcc, "gcc gpu memnoc gfx", GCC_GPU_MEMNOC_GFX, 0);
        (VOID)EnableBranch(gcc, "gcc gpu snoc dvm", GCC_GPU_SNOC_DVM, 0);
        // The "axi" clock of the Linux gmu node.  Without it the GMU's first DDR read
        // (the HFI queue, right after the doorbell) has no path to memory.
        (VOID)EnableBranch(gcc, "gcc ddrss gpu axi", GCC_DDRSS_GPU_AXI, 0);
        (VOID)EnableBranch(gpucc, "gpu smmu vote", GPU_CC_SMMU_VOTE, 0);
    }
    (VOID)TracedRead("gpucc cx gdscr after", gpucc, GPU_CX_GDSCR);
    (VOID)TracedRead("gpucc ahb cbcr after", gpucc, 0x1078);
    (VOID)TracedRead("gpucc cx gmu cbcr after", gpucc, 0x1098);
    (VOID)TracedRead("gpucc gx gdscr after", gpucc, 0x100C);
    LogValue("probe done", 0);
out:
    if (gpucc != NULL) {
        MmUnmapIoSpace((PVOID)gpucc, GPUCC_SIZE);
    }
    if (gcc != NULL) {
        MmUnmapIoSpace((PVOID)gcc, PAGE_SIZE);
    }
}

#if ELISH_SMMU_PROBE
static BOOLEAN ClockRunning(const CHAR *name, volatile UCHAR *base, ULONG reg)
{
    ULONG value = TracedRead(name, base, reg);

    return (value & CBCR_ENABLE) != 0 && (value & CBCR_CLK_OFF) == 0;
}

// What the firmware left in the stream match and context bank registers, to compare with
// the SC8180X stream maps that qcsmmu writes.  Counts come from ID0/ID1, bounded so every
// read stays inside the mapping.  Context banks start after the NUMPAGE global pages.
static VOID DumpSmmuConfig(volatile UCHAR *smmu, ULONG idr0, ULONG idr1)
{
    ULONG smrs = idr0 & 0xFF, cbs = idr1 & 0xFF, cbBase, n;

    cbBase = (1u << (((idr1 >> 28) & 7) + 1)) * PAGE_SIZE;
    LogValue("smmu smr count", smrs);
    LogValue("smmu cb count", cbs);
    LogValue("smmu cb base", cbBase);
    if (smrs > SMMU_MAX_SMR) {
        smrs = SMMU_MAX_SMR;
    }
    if (cbs > SMMU_MAX_CB) {
        cbs = SMMU_MAX_CB;
    }
    for (n = 0; n < smrs; n++) {
        LogValue("smmu smr index", n);
        (VOID)TracedRead("smmu smr", smmu, SMMU_SMR(n));
        (VOID)TracedRead("smmu s2cr", smmu, SMMU_S2CR(n));
    }
    for (n = 0; n < cbs; n++) {
        LogValue("smmu cb index", n);
        (VOID)TracedRead("smmu cbar", smmu, SMMU_CBAR(n));
        (VOID)TracedRead("smmu cba2r", smmu, SMMU_CBA2R(n));
        if (cbBase + (n + 1) * PAGE_SIZE > SMMU_SIZE) {
            LogValue("smmu cb page outside the map, skipped", n);
            continue;
        }
        (VOID)TracedRead("smmu cb sctlr", smmu, cbBase + n * PAGE_SIZE + SMMU_CB_SCTLR);
        (VOID)TracedRead("smmu cb ttbr0 lo", smmu, cbBase + n * PAGE_SIZE + SMMU_CB_TTBR0_LO);
        (VOID)TracedRead("smmu cb contextidr", smmu,
                         cbBase + n * PAGE_SIZE + SMMU_CB_CONTEXTIDR);
        (VOID)TracedRead("smmu cb fsr", smmu, cbBase + n * PAGE_SIZE + SMMU_CB_FSR);
    }
}

// The only writes: the last SMR, and only while it is 0 (not valid), gets a stream ID with
// VALID still clear, so no stream is matched, is read back, then gets its 0 again.  A read
// back of the pattern shows the write reached the register (v0.10 wrote 0 over 0).
#define SMR_TEST_PATTERN    0x00000ABCu     // ID field only, bit 31 VALID clear

static VOID WriteTestSmr(volatile UCHAR *smmu, ULONG smrs)
{
    ULONG reg, value;

    if (smrs == 0 || smrs > SMMU_MAX_SMR) {
        LogValue("smmu write test skipped, smr count", smrs);
        return;
    }
    reg = SMMU_SMR(smrs - 1);
    value = TracedRead("smmu write test smr before", smmu, reg);
    if (value != 0) {
        LogValue("smmu write test skipped, smr in use", value);
        return;
    }
    LogValue("about to write pattern", reg);
    WriteLog(g_copy);
    RscWrite(smmu, reg, SMR_TEST_PATTERN);
    LogValue("smmu write test written", SMR_TEST_PATTERN);
    WriteLog(g_copy);
    (VOID)TracedRead("smmu write test smr pattern", smmu, reg);
    (VOID)TracedRead("smmu write test sgfsr", smmu, SMMU_SGFSR);
    LogValue("about to restore", reg);
    WriteLog(g_copy);
    RscWrite(smmu, reg, value);
    (VOID)TracedRead("smmu write test smr restored", smmu, reg);
    (VOID)TracedRead("smmu write test sgfsr after", smmu, SMMU_SGFSR);
}

// The SMMU registers are touched only while everything the boot probe turned
// on is still on, since an access to an unclocked block can hang the bus.
static VOID ProbeGpuSmmu(VOID)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *gcc, *gpucc, *smmu = NULL;
    ULONG idr0, idr1;
    BOOLEAN ready;

    LogValue("smmu probe start", 0);
    pa.QuadPart = (LONGLONG)GCC_GPU_PAGE;
    gcc = MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = (LONGLONG)GPUCC_BASE;
    gpucc = MmMapIoSpaceEx(pa, GPUCC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (gcc == NULL || gpucc == NULL) {
        LogValue("smmu probe map failed", 0);
        goto out;
    }
    ready = ClockRunning("smmu gcc cfg ahb", gcc, GCC_GPU_CFG_AHB);
    ready = ready && (TracedRead("smmu cx gds status", gpucc, GPU_CX_GDS_HW_CTRL) &
                      GDSC_PWR_ON) != 0;
    ready = ready && ClockRunning("smmu gpucc ahb", gpucc, 0x1078);
    ready = ready && ClockRunning("smmu gcc memnoc gfx", gcc, GCC_GPU_MEMNOC_GFX);
    ready = ready && ClockRunning("smmu gcc snoc dvm", gcc, GCC_GPU_SNOC_DVM);
    ready = ready && ClockRunning("smmu vote", gpucc, GPU_CC_SMMU_VOTE);
    if (!ready) {
        LogValue("smmu not powered, not read", 0);
        goto out;
    }
    pa.QuadPart = (LONGLONG)GPU_SMMU_BASE;
    smmu = MmMapIoSpaceEx(pa, SMMU_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (smmu == NULL) {
        LogValue("smmu map failed", 0);
        goto out;
    }
    (VOID)TracedRead("smmu scr0", smmu, SMMU_SCR0);
    idr0 = TracedRead("smmu idr0", smmu, SMMU_SIDR0);
    idr1 = TracedRead("smmu idr1", smmu, SMMU_SIDR1);
    (VOID)TracedRead("smmu idr2", smmu, SMMU_SIDR2);
    (VOID)TracedRead("smmu idr7", smmu, SMMU_SIDR7);
    (VOID)TracedRead("smmu sgfsr", smmu, SMMU_SGFSR);
    DumpSmmuConfig(smmu, idr0, idr1);
    WriteTestSmr(smmu, idr0 & 0xFF);
    LogValue("smmu probe done", 0);
out:
    if (smmu != NULL) {
        MmUnmapIoSpace((PVOID)smmu, SMMU_SIZE);
    }
    if (gpucc != NULL) {
        MmUnmapIoSpace((PVOID)gpucc, GPUCC_SIZE);
    }
    if (gcc != NULL) {
        MmUnmapIoSpace((PVOID)gcc, PAGE_SIZE);
    }
}
#endif

// Log the breadcrumb page when it changed; pass is the log pass it was seen in.
static VOID LogCrumb(ULONG pass)
{
    static ULONG last[CRUMB_WORDS];
    ULONG now[CRUMB_WORDS], i;

    if (g_crumb == NULL) {
        return;
    }
    for (i = 0; i < CRUMB_WORDS; i++) {
        now[i] = READ_REGISTER_ULONG(&g_crumb[i]);
    }
    if (RtlCompareMemory(now, last, sizeof(now)) == sizeof(now)) {
        return;
    }
    RtlCopyMemory(last, now, sizeof(now));
    LogValue("crumb pass", pass);
    LogValue("crumb magic", now[0]);
    LogValue("crumb last bar", now[1]);
    LogValue("crumb bars", now[2]);
    LogValue("crumb last access", now[3]);
    LogValue("crumb access value", now[4]);
    LogValue("crumb accesses", now[5]);
}

// gmu_run.c logs through this.  Each line goes into the main log in memory (written
// once when the run returns) and is appended to elish-gmu.log at once, so it is on
// disk before the next step runs.
static VOID GmuLog(PVOID context, const CHAR *name, ULONG value)
{
    UNREFERENCED_PARAMETER(context);
    LogValue(name, value);
    if (g_gmuLog != NULL) {
        ULONG used = AppendText(g_gmuLog, g_gmuUsed, GMU_LOG_SIZE, name);

        used = AppendText(g_gmuLog, used, GMU_LOG_SIZE, " = ");
        used = AppendHex(g_gmuLog, used, GMU_LOG_SIZE, value);
        used = AppendText(g_gmuLog, used, GMU_LOG_SIZE, "\r\n");
        g_gmuUsed = used;
    }
    GmuWriteLog();
}

static KSTART_ROUTINE LogThread;

static VOID LogThread(PVOID Context)
{
    LARGE_INTEGER fast, slow;
    ULONG pass;

    UNREFERENCED_PARAMETER(Context);
    fast.QuadPart = -2ll * 10000000;
    slow.QuadPart = -30ll * 10000000;
    for (pass = 0; pass < LOG_FAST + LOG_PASSES; pass++) {
        // The first write waits 30 s as before v0.12: v0.12b, writing from 2 s on, stopped
        // for good after pass 3 (the file write blocked before the boot volume was up).
        KeDelayExecutionThread(KernelMode, FALSE, pass > 0 && pass < LOG_FAST ? &fast : &slow);
        g_fileReady = TRUE;
        g_pass = pass;
        LogCrumb(pass);
        WriteLog(g_copy);
        if (pass == GMU_RUN_PASS) {
            (VOID)GmuRunOnce(GmuLog, NULL);
            WriteLog(g_copy);
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS EvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    static PEP_INFORMATION info;
    WDFDEVICE device;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);
    Bar(1);
    status = WdfDeviceCreate(&Init, WDF_NO_OBJECT_ATTRIBUTES, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    // The INF also binds TSENS, ADC and BCL ids to this service; PoFx takes one plugin.
    if (g_registered) {
        return STATUS_SUCCESS;
    }
    g_registered = TRUE;
    info.Version = PEP_INFORMATION_VERSION;
    info.Size = sizeof(info);
    info.AcceptDeviceNotification = AcceptDevice;
    info.AcceptProcessorNotification = NULL;
    info.AcceptAcpiNotification = AcceptAcpi;
    g_kernel.Version = PEP_KERNEL_INFORMATION_VERSION;
    g_kernel.Size = sizeof(g_kernel);
    status = PoFxRegisterPluginEx(&info, 0, &g_kernel);
    if (NT_SUCCESS(status)) {
        Bar(2);
    } else {
        Bar(3);
        Strip(2500, (ULONG)status);
    }
    if (g_log != NULL && g_copy != NULL) {
        HANDLE thread;

        ProbeGpuClockController();
#if ELISH_WLAN_VREG_VOTE
        VoteWlanRails();
#endif

        if (NT_SUCCESS(PsCreateSystemThread(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                                            LogThread, NULL))) {
            ZwClose(thread);
        }
    }
    // Windows runs without a plugin, so a refusal must not fail the device.
    return STATUS_SUCCESS;
}

DRIVER_INITIALIZE DriverEntry;

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;
    PHYSICAL_ADDRESS pa;

    pa.QuadPart = (LONGLONG)FB_BASE;
    g_fb = MmMapIoSpaceEx(pa, FB_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    Bar(0);
    KeInitializeSpinLock(&g_logLock);
    g_log = ExAllocatePoolWithTag(NonPagedPoolNx, LOG_SIZE, LOG_TAG);
    g_copy = ExAllocatePoolWithTag(NonPagedPoolNx, 2 * LOG_SIZE, LOG_TAG);
    g_gmuLog = ExAllocatePoolWithTag(NonPagedPoolNx, GMU_LOG_SIZE, LOG_TAG);
    pa.QuadPart = (LONGLONG)CRUMB_PAGE;
    g_crumb = MmMapIoSpaceEx(pa, PAGE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (g_crumb != NULL) {
        ULONG i;

        for (i = 0; i < CRUMB_WORDS; i++) {
            WRITE_REGISTER_ULONG(&g_crumb[i], 0);
        }
    }
    if (g_log != NULL) {
        LogValue("crumb page mapped", g_crumb != NULL);
    }
    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES,
                           &config, WDF_NO_HANDLE);
}
