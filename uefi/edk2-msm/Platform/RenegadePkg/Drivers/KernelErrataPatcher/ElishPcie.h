/** @file

  elish (Xiaomi Pad 5 Pro, SM8250) Wi-Fi step W1: power QCA6390's WLAN side
  (WLAN_EN), bring up PCIe0 (GDSC, clocks, resets, PARF, QMP PHY, PERST,
  LTSSM) by direct register access and read the endpoint's config header.
  Include after ElishNt36Spi.h (shares its GCC/TLMM definitions and ELISH_*
  accessors).

  Sources: elish runtime DT (qcom,pcie@1c00000: reg, phy-sequence, PERST
  gpio79, CLKREQ gpio80, WAKE gpio81; cnss WLAN_EN gpio20), Linux v6.12
  gcc-sm8250.c (clocks/GDSC/BCRs), pinctrl-sm8250.c (all four pins are in the
  NORTH tile; gpio80 function 1 = pci_e0) and pcie-qcom.c (ops 2.7.0, which
  SM8250's 1.9.0 controller uses).  The PHY supplies (pm8150 L5 0.88 V, L9
  1.2 V) are proxy-enabled by the boot chain and also feed UFS/USB, so they
  are assumed on.

**/

#ifndef ELISH_PCIE_H_
#define ELISH_PCIE_H_

#define ELISH_PCIE0_PARF         0x01C00000ULL
#define ELISH_PCIE0_PHY          0x01C06000ULL
#define ELISH_PCIE0_DBI          0x60000000ULL
#define ELISH_PCIE0_ELBI         0x60000F20ULL
#define ELISH_PCIE0_IATU         0x60001000ULL
#define ELISH_PCIE0_CONF         0x60100000ULL

// GCC (gcc-sm8250.c).  The six PCIe0 branches are voted in 0x52008 BIT(0-5):
// slv_axi, mstr_axi, cfg_ahb, aux, pipe, slv_q2a_axi.
#define ELISH_GCC_VOTE_PCIE0     0x3fu
#define ELISH_GCC_PCIE0_BCR      0x6b000
#define ELISH_GCC_PCIE0_GDSCR    0x6b004
#define ELISH_GCC_PCIE0_AUX_RCG  0x6b038
#define ELISH_GCC_PCIE0_PHY_BCR  0x6c01c
#define ELISH_GCC_REFGEN_RCG     0x6f014
#define ELISH_GCC_REFGEN_CBCR    0x6f02c
#define ELISH_GCC_WIFI_CLKREF    0x8c004
#define ELISH_GCC_DDRSS_TBU_CBCR 0x8d058
#define ELISH_GCC_AGGRE_TBU_CBCR 0x9000c
#define ELISH_GDSC_PWR_ON        (1u << 31)

// TLMM (NORTH tile).  OE / output bit are shared with ElishBtUart.h.
#ifndef ELISH_TLMM_OE
#define ELISH_TLMM_OE            (1u << 9)
#define ELISH_TLMM_IO_OUT        (1u << 1)
#endif
#define ELISH_GPIO_WLAN_EN       20u
#define ELISH_GPIO_PCIE0_PERST   79u
#define ELISH_GPIO_PCIE0_CLKREQ  80u
#define ELISH_GPIO_PCIE0_WAKE    81u

// PARF (pcie-qcom.c).
#define PARF_SYS_CTRL                 0x000
#define PARF_PM_CTRL                  0x020
#define PARF_PHY_CTRL                 0x040
#define PARF_DBI_BASE_ADDR            0x168
#define PARF_MHI_CLOCK_RESET_CTRL     0x174
#define PARF_AXI_MSTR_WR_ADDR_HALT_V2 0x1a8
#define PARF_LTSSM                    0x1b0
#define PARF_SLV_ADDR_SPACE_SIZE      0x358
#define PARF_DEVICE_TYPE              0x1000

// QMP PHY: power-down control / PCS status (DT phy-power-down-offset and
// phy-status-offset/-bit).
#define ELISH_PCIE0_PHY_PWRDN    0x840
#define ELISH_PCIE0_PHY_STATUS   0x814
#define ELISH_PCIE0_PHY_READY    (1u << 6)   // PHYSTATUS: 1 = not ready

#define ELBI_SYS_STTS            0x08
#define ELBI_XMLH_LINK_UP        (1u << 10)

typedef struct {
  unsigned int  Result;        // 0 = endpoint header read; else failing step
  unsigned int  GdscBefore;    // GDSCR as found (bit 31 = already powered)
  unsigned int  Gdsc;          // GDSCR after enabling
  unsigned int  ClkOff;        // CLK_OFF bits of aux/cfg/mstr/slv/q2a/refgen (bit n)
  unsigned int  ParfVersion;   // PARF 0x1000 DEVICE_TYPE read back
  unsigned int  PhyStatus;     // PCS status after the sequence (bit 6 clear = ready)
  unsigned int  PhyWaitUs;
  unsigned int  WakeLevel;     // gpio81 after WLAN_EN (endpoint drives WAKE# low?)
  unsigned int  Elbi;          // ELBI_SYS_STTS when the wait ended
  unsigned int  Ltssm;         // PARF_LTSSM when the wait ended (state in [5:0])
  unsigned int  LinkWaitMs;
  unsigned int  RcId;          // root port DBI 0x00 (vendor/device)
  unsigned int  LinkStatus;    // root port LNKCTL/LNKSTA (DBI 0x80)
  unsigned int  EpId;          // endpoint 0x00 (expect 0x110117cb)
  unsigned int  EpClassRev;    // endpoint 0x08
  unsigned int  EpSubsys;      // endpoint 0x2c (INF needs 0x010817cb)
  unsigned int  EpBar0;        // endpoint 0x10
  // v156 (W3): ECAM hand-off to Windows.
  unsigned int  RcClass;       // root port 0x08 after the class fix (0x0604xxxx)
  unsigned int  SysCtrl;       // PARF_SYS_CTRL with both blockers enabled
  unsigned int  Blk0;          // bus 0 dev 1 read (expect ffffffff, blocked)
  unsigned int  Blk1;          // bus 1 dev 1 read (expect ffffffff, blocked)
  unsigned int  Ecam1;         // bus 1 dev 0 read through ECAM (= EpId)
  unsigned int  SmmuCr0;       // apps SMMU sCR0 (bit 10 USFCFG: 1 = fault unmatched)
  unsigned int  SmmuIdr0;      // NUMSMRG in [7:0]
  unsigned int  SmmuMatch;     // first SMR matching SID 0x1c00, or 0xff
  unsigned int  SmmuS2cr;      // its S2CR (type [17:16]: 1 = bypass)
  unsigned int  SmmuRoot;      // matching index for root-port SID, or 0xff
  unsigned int  SmmuEp;        // matching index for endpoint SID, or 0xff
  // v157: bypass stream for the PCIe0 SIDs.
  unsigned int  SmmuIdr1;      // PAGESIZE [31], NUMPAGENDXB [30:28], NUMCB [7:0]
  unsigned int  BypMode;       // 0 none, 1 S2CR bypass, 2 context-bank bypass, 0xEn error n
  unsigned int  BypIdx;        // SMR/S2CR index used
  unsigned int  BypCb;         // context bank used (mode 2)
  unsigned int  BypSmr;        // SMR read back
  unsigned int  BypS2cr;       // S2CR read back
  unsigned int  BypCbar;       // CBAR read back (mode 2)
  unsigned int  BypIdx2;       // 0xff when only the endpoint rule is installed
  unsigned int  BypSmr2;       // second SMR readback
  unsigned int  BypS2cr2;      // second S2CR readback
  unsigned int  SidHash;       // v167: BDF-to-SID slot of the endpoint (0x15)
  unsigned int  SidEntry;      // v167: its entry read back (0x01000100)
} ELISH_PCIE_PROBE;

static void
ElishPciePinsInit (unsigned long long North)
{
  // ctl: pull[1:0] (1 down, 3 up), function[5:2], OE[9]; 2 mA (drive 0).
  ELISH_WR32(ELISH_TLMM_IO(North, ELISH_GPIO_PCIE0_PERST), 0);
  ELISH_WR32(ELISH_TLMM_CTL(North, ELISH_GPIO_PCIE0_PERST), ELISH_TLMM_OE | 1u);
  ELISH_WR32(ELISH_TLMM_CTL(North, ELISH_GPIO_PCIE0_CLKREQ), (1u << 2) | 3u);
  ELISH_WR32(ELISH_TLMM_CTL(North, ELISH_GPIO_PCIE0_WAKE), 3u);
  ELISH_WR32(ELISH_TLMM_IO(North, ELISH_GPIO_WLAN_EN), 0);
  ELISH_WR32(ELISH_TLMM_CTL(North, ELISH_GPIO_WLAN_EN), ELISH_TLMM_OE | 1u);
}

static void
ElishRcgUpdate (unsigned long long Rcg, unsigned int Cfg)
{
  unsigned int Wait;

  ELISH_WR32(Rcg + 4, Cfg);
  ELISH_WR32(Rcg, ELISH_RD32(Rcg) | 1u);
  for (Wait = 0; Wait < 1000 && (ELISH_RD32(Rcg) & 1u); Wait++) {
    ELISH_UDELAY(1);
  }
}

static void
ElishBcrPulse (unsigned long long Bcr)
{
  ELISH_WR32(Bcr, 1u);
  ELISH_UDELAY(1000);
  ELISH_WR32(Bcr, 0u);
  ELISH_UDELAY(1000);
}

static void
ElishPcieClocksOn (unsigned long long Gcc, ELISH_PCIE_PROBE *Probe)
{
  static const unsigned int Cbcr[] = {
    0x6b028, 0x6b024, 0x6b01c, 0x6b014, 0x6b010, ELISH_GCC_REFGEN_CBCR
  };
  unsigned int Index, Wait;

  // aux: 19.2 MHz = XO (source 0) / 1; refgen: 100 MHz = GPLL0 main
  // (source 1) / 6, half-integer divider field 2 * 6 - 1.
  ElishRcgUpdate(Gcc + ELISH_GCC_PCIE0_AUX_RCG, 0);
  ElishRcgUpdate(Gcc + ELISH_GCC_REFGEN_RCG, (1u << 8) | 11u);
  ELISH_WR32(Gcc + ELISH_GCC_VOTE, ELISH_RD32(Gcc + ELISH_GCC_VOTE) |
      ELISH_GCC_VOTE_PCIE0);
  ELISH_WR32(Gcc + ELISH_GCC_REFGEN_CBCR, ELISH_RD32(Gcc + ELISH_GCC_REFGEN_CBCR) | 1u);
  ELISH_WR32(Gcc + ELISH_GCC_WIFI_CLKREF, ELISH_RD32(Gcc + ELISH_GCC_WIFI_CLKREF) | 1u);
  ELISH_WR32(Gcc + ELISH_GCC_DDRSS_TBU_CBCR, ELISH_RD32(Gcc + ELISH_GCC_DDRSS_TBU_CBCR) | 1u);
  ELISH_WR32(Gcc + ELISH_GCC_AGGRE_TBU_CBCR, ELISH_RD32(Gcc + ELISH_GCC_AGGRE_TBU_CBCR) | 1u);

  Probe->ClkOff = 0;
  for (Index = 0; Index < sizeof(Cbcr) / sizeof(Cbcr[0]); Index++) {
    for (Wait = 0; Wait < 1000; Wait++) {
      if ((ELISH_RD32(Gcc + Cbcr[Index]) & ELISH_CBCR_CLK_OFF) == 0) {
        break;
      }
      ELISH_UDELAY(1);
    }
    if (Wait == 1000) {
      Probe->ClkOff |= 1u << Index;
    }
  }
}

static int
ElishPciePhyInit (ELISH_PCIE_PROBE *Probe)
{
  // DT qcom,phy-sequence: <offset value delay_us> triples, starting with
  // POWER_DOWN_CONTROL = 3 and ending with SW_RESET = 0, START_CONTROL = 3.
  static const unsigned short Seq[][2] = {
    {0x840,0x03},{0x094,0x08},{0x154,0x34},{0x16c,0x08},{0x058,0x0f},
    {0x0a4,0x42},{0x110,0x24},{0x11c,0x03},{0x118,0xb4},{0x10c,0x02},
    {0x1bc,0x11},{0x0bc,0x82},{0x0d4,0x03},{0x0d0,0x55},{0x0cc,0x55},
    {0x0b0,0x1a},{0x0ac,0x0a},{0x0c4,0x68},{0x0e0,0x02},{0x0dc,0xaa},
    {0x0d8,0xab},{0x0b8,0x34},{0x0b4,0x14},{0x158,0x01},{0x074,0x06},
    {0x07c,0x16},{0x084,0x36},{0x078,0x06},{0x080,0x16},{0x088,0x36},
    {0x1b0,0x1e},{0x1ac,0xca},{0x1b8,0x18},{0x1b4,0xa2},{0x050,0x07},
    {0x010,0x01},{0x01c,0x31},{0x020,0x01},{0x024,0xde},{0x028,0x07},
    {0x030,0x4c},{0x034,0x06},{0x29c,0x12},{0x284,0x35},{0x23c,0x11},
    {0x51c,0x03},{0x518,0x1c},{0x524,0x1e},{0x4e8,0x00},{0x4ec,0x0e},
    {0x4f0,0x4a},{0x4f4,0x0f},{0x5b4,0x04},{0x434,0x7f},{0x444,0x70},
    {0x510,0x17},{0x4d4,0x04},{0x4d8,0x07},{0x598,0xd4},{0x59c,0x54},
    {0x5a0,0xdb},{0x5a4,0x3b},{0x5a8,0x31},{0x584,0x24},{0x588,0xe4},
    {0x58c,0xec},{0x590,0x3b},{0x594,0x36},{0x570,0x3f},{0x574,0x3f},
    {0x578,0xff},{0x57c,0x7f},{0x580,0x14},{0x4fc,0x00},{0x4f8,0xc0},
    {0x460,0x30},{0x464,0x00},{0x5bc,0x0c},{0x4dc,0x1b},{0x408,0x0c},
    {0x414,0x03},{0x5b8,0x30},{0x9a4,0x01},{0xc90,0x00},{0xc40,0x01},
    {0xc48,0x01},{0xc50,0x00},{0xcb4,0x33},{0xcbc,0x00},{0xce0,0x58},
    {0xca4,0x0f},{0x048,0x90},{0xc1c,0xc1},{0x988,0x77},{0x998,0x0b},
    {0x8dc,0x0d},{0x9ec,0x12},{0x800,0x00},{0x844,0x03},
  };
  unsigned int Index;

  for (Index = 0; Index < sizeof(Seq) / sizeof(Seq[0]); Index++) {
    ELISH_WR32(ELISH_PCIE0_PHY + Seq[Index][0], Seq[Index][1]);
  }
  for (Probe->PhyWaitUs = 0; Probe->PhyWaitUs < 20000; Probe->PhyWaitUs += 10) {
    Probe->PhyStatus = ELISH_RD32(ELISH_PCIE0_PHY + ELISH_PCIE0_PHY_STATUS);
    if ((Probe->PhyStatus & ELISH_PCIE0_PHY_READY) == 0) {
      return 0;
    }
    ELISH_UDELAY(10);
  }
  return 1;
}

// PARF ECAM / slave-AXI blockers (pcie-qcom.c, and the SDM845 Windows
// pcie.asl MSC0/REB0/EEB0 methods).
#define PARF_BLOCK_SLV_AXI_BASE       0x360   // WR base/hi, limit/hi, RD base/hi, limit/hi
#define PARF_ECAM_BASE                0x380
#define PARF_BLOCK_SLV_AXI_BASE_2     0x398
#define PARF_ECAM_BLOCKER_EN          (1u << 26)
#define PARF_ECAM_BLOCKER_EN_2        (1u << 30)
#define DBI_RO_WR_EN                  0x8bc
#define ELBI_CS2_ENABLE               0xa4    // ELBI + 0xa4 = DBI 0xfc4

#define ELISH_APPS_SMMU               0x15000000ULL
#define ELISH_PCIE0_SID               0x1c00u
// v160 endpoint-only bypass rule; 0 = leave the SMMU untouched (v156).
// v162: back on, now that PPTT (v161) let NDIS start miniports at all.
#define ELISH_PCIE_SMMU_BYPASS        1

static void
ElishParfBlock (unsigned long long Reg, unsigned int Base, unsigned int Limit)
{
  ELISH_WR32(Reg + 0x00, Base);
  ELISH_WR32(Reg + 0x04, 0);
  ELISH_WR32(Reg + 0x08, Limit);
  ELISH_WR32(Reg + 0x0c, 0);
  ELISH_WR32(Reg + 0x10, Base);
  ELISH_WR32(Reg + 0x14, 0);
  ELISH_WR32(Reg + 0x18, Limit);
  ELISH_WR32(Reg + 0x1c, 0);
}

// Leave PCIe0 as a generic ECAM host for Windows (MCFG: 0x60000000, buses
// 0-1): bus 0 = root port DBI, bus 1 = iATU CFG0 window at +1 MB.  Every
// other function on either bus is blocked so pci.sys reads all-ones there
// instead of DBI aliases or an Unsupported Request abort.
static void
ElishPcieEcamSetup (ELISH_PCIE_PROBE *Probe)
{
  unsigned long long Parf = ELISH_PCIE0_PARF;
  unsigned long long Dbi = ELISH_PCIE0_DBI;
  unsigned int SysCtrl;

  // Root port: bridge class, L0s off (DT qcom,no-l0s), BAR0/1 disabled via
  // the CS2 (DBI2) shadow so pci.sys assigns it nothing.
  ELISH_WR32(Dbi + DBI_RO_WR_EN, 1u);
  ELISH_WR32(Dbi + 0x08, (ELISH_RD32(Dbi + 0x08) & 0xffu) | 0x06040000u);
  ELISH_WR32(Dbi + 0x7c, ELISH_RD32(Dbi + 0x7c) & ~(1u << 10));
  ELISH_WR32(ELISH_PCIE0_ELBI + ELBI_CS2_ENABLE, 1u);
  ELISH_WR32(Dbi + 0x10, 0);
  ELISH_WR32(Dbi + 0x14, 0);
  ELISH_WR32(ELISH_PCIE0_ELBI + ELBI_CS2_ENABLE, 0);
  ELISH_WR32(Dbi + DBI_RO_WR_EN, 0);
  Probe->RcClass = ELISH_RD32(Dbi + 0x08);

  ELISH_WR32(Parf + PARF_ECAM_BASE, (unsigned int)ELISH_PCIE0_DBI);
  ELISH_WR32(Parf + PARF_ECAM_BASE + 4, 0);
  SysCtrl = ELISH_RD32(Parf + PARF_SYS_CTRL) & ~(PARF_ECAM_BLOCKER_EN | PARF_ECAM_BLOCKER_EN_2);
  ELISH_WR32(Parf + PARF_SYS_CTRL, SysCtrl);
  ElishParfBlock(Parf + PARF_BLOCK_SLV_AXI_BASE, (unsigned int)ELISH_PCIE0_DBI + 0x1000u,
      (unsigned int)ELISH_PCIE0_DBI + 0xfffffu);
  ElishParfBlock(Parf + PARF_BLOCK_SLV_AXI_BASE_2, (unsigned int)ELISH_PCIE0_CONF + 0x1000u,
      (unsigned int)ELISH_PCIE0_CONF + 0xfffffu);
  ELISH_WR32(Parf + PARF_SYS_CTRL, SysCtrl | PARF_ECAM_BLOCKER_EN | PARF_ECAM_BLOCKER_EN_2);
  Probe->SysCtrl = ELISH_RD32(Parf + PARF_SYS_CTRL);

  Probe->Blk0 = ELISH_RD32(Dbi + 0x8000);                // bus 0 dev 1
  Probe->Blk1 = ELISH_RD32(ELISH_PCIE0_CONF + 0x8000);   // bus 1 dev 1
  Probe->Ecam1 = ELISH_RD32(ELISH_PCIE0_CONF);
}

// Read-only look at the apps SMMU: is the PCIe0 stream ID (DT iommu-map
// 0x1c00) matched by a stream-match register, and as what?  Device DMA (MHI
// rings, firmware, MSI writes) goes through it.
#define SMMU_SMR(n)              (ELISH_APPS_SMMU + 0x800 + 4 * (n))
#define SMMU_S2CR(n)             (ELISH_APPS_SMMU + 0xc00 + 4 * (n))
#define SMMU_SMR_VALID           (1u << 31)
#define SMMU_S2CR_TYPE(v)        (((v) >> 16) & 3u)
#define SMMU_S2CR_TRANS          0u
#define SMMU_S2CR_BYPASS         1u
#define SMMU_CBAR_S1_S2BYPASS    (1u << 16)
// The device tree maps root RID 0 to SID 0x1c00 and endpoint RID 0x100 to
// SID 0x1c01. Only the endpoint is the Wi-Fi DMA master. Keep the root stream
// untouched to isolate the boot regression observed with v159.

static int
ElishSmrHits (unsigned int Smr, unsigned int Sid)
{
  unsigned int Mask = (Smr >> 16) & 0x7fffu;

  return (Smr & SMMU_SMR_VALID) && ((Smr ^ Sid) & ~Mask & 0x7fffu) == 0;
}

static void
ElishSmmuLook (ELISH_PCIE_PROBE *Probe)
{
  unsigned int Count, Index, Smr;

  Probe->SmmuCr0 = ELISH_RD32(ELISH_APPS_SMMU);
  Probe->SmmuIdr0 = ELISH_RD32(ELISH_APPS_SMMU + 0x20);
  Probe->SmmuIdr1 = ELISH_RD32(ELISH_APPS_SMMU + 0x24);
  Probe->SmmuMatch = 0xff;
  Probe->SmmuRoot = 0xff;
  Probe->SmmuEp = 0xff;
  Count = Probe->SmmuIdr0 & 0xffu;
  if (Count > 128) {
    Count = 128;
  }
  for (Index = 0; Index < Count; Index++) {
    Smr = ELISH_RD32(SMMU_SMR(Index));
    if (ElishSmrHits(Smr, ELISH_PCIE0_SID)) {
      Probe->SmmuRoot = Index;
    }
    if (ElishSmrHits(Smr, ELISH_PCIE0_SID + 1)) {
      Probe->SmmuEp = Index;
    }
    if (Probe->SmmuMatch == 0xff &&
        (Probe->SmmuRoot == Index || Probe->SmmuEp == Index)) {
      Probe->SmmuMatch = Index;
      Probe->SmmuS2cr = ELISH_RD32(SMMU_S2CR(Index));
    }
  }
}

// Give the PCIe0 endpoint stream an identity path through the apps SMMU,
// which otherwise faults them (sCR0.USFCFG = 1, no matching SMR; v156).
// Same as Linux arm-smmu-qcom.c: try an S2CR of type BYPASS; QHEE firmware
// may turn that into FAULT, in which case bypass is emulated with the last
// context bank set to "stage 1, stage 2 bypass" with SCTLR.M = 0.
static void
ElishSmmuBypassPcie (ELISH_PCIE_PROBE *Probe)
{
  unsigned long long PageSize, Gr1, CbBase;
  unsigned int Count, NumCb, Index, Cb, Used = 1, S2cr;
  unsigned int OldSmr, OldS2cr;
  unsigned int OldCbar = 0, OldSctlr = 0;

  Probe->BypIdx2 = 0xff;
  if (Probe->SmmuEp != 0xff) {
    Probe->BypMode = 0xe1;          // endpoint already mapped; do not overlap
    return;
  }
  Count = Probe->SmmuIdr0 & 0xffu;
  if (Count > 128) {
    Count = 128;
  }
  for (Index = 0; Index < Count; Index++) {
    if ((ELISH_RD32(SMMU_SMR(Index)) & SMMU_SMR_VALID) == 0) {
      break;
    }
  }
  if (Index == Count) {
    Probe->BypMode = 0xe2;          // no free stream-match register
    return;
  }
  Probe->BypIdx = Index;
  OldSmr = ELISH_RD32(SMMU_SMR(Index));
  OldS2cr = ELISH_RD32(SMMU_S2CR(Index));

  // 1. Direct bypass.
  ELISH_WR32(SMMU_S2CR(Index), SMMU_S2CR_BYPASS << 16);
  S2cr = ELISH_RD32(SMMU_S2CR(Index));
  if (SMMU_S2CR_TYPE(S2cr) == SMMU_S2CR_BYPASS) {
    Probe->BypMode = 1;
  } else {
    // 2. Context-bank bypass.  Layout from IDR1: GR1 is page 1, context
    // banks start after 2^(NUMPAGENDXB + 1) pages.
    PageSize = (Probe->SmmuIdr1 & (1u << 31)) ? 0x10000 : 0x1000;
    NumCb = Probe->SmmuIdr1 & 0xffu;
    Gr1 = ELISH_APPS_SMMU + PageSize;
    CbBase = ELISH_APPS_SMMU + (PageSize << (((Probe->SmmuIdr1 >> 28) & 7u) + 1));
    if (NumCb == 0) {
      Probe->BypMode = 0xe3;
      ELISH_WR32(SMMU_S2CR(Probe->BypIdx), OldS2cr);
      return;
    }
    // Highest context bank no valid stream points at.
    for (Cb = NumCb; Cb-- > 0;) {
      Used = 0;
      for (Index = 0; Index < Count && !Used; Index++) {
        S2cr = ELISH_RD32(SMMU_S2CR(Index));
        Used = (ELISH_RD32(SMMU_SMR(Index)) & SMMU_SMR_VALID) &&
            SMMU_S2CR_TYPE(S2cr) == SMMU_S2CR_TRANS && (S2cr & 0xffu) == Cb;
      }
      if (!Used) {
        break;
      }
    }
    if (Used || CbBase + (Cb + 1) * PageSize > ELISH_APPS_SMMU + 0x100000) {
      Probe->BypMode = 0xe4;        // no free bank inside the mapped 1 MB
      ELISH_WR32(SMMU_S2CR(Probe->BypIdx), OldS2cr);
      return;
    }
    Probe->BypCb = Cb;
    OldSctlr = ELISH_RD32(CbBase + Cb * PageSize);
    OldCbar = ELISH_RD32(Gr1 + 4 * Cb);
    ELISH_WR32(CbBase + Cb * PageSize, 0);              // CBn_SCTLR: M = 0
    ELISH_WR32(Gr1 + 4 * Cb, SMMU_CBAR_S1_S2BYPASS);    // GR1 CBARn
    Probe->BypCbar = ELISH_RD32(Gr1 + 4 * Cb);
    ELISH_WR32(SMMU_S2CR(Probe->BypIdx), (SMMU_S2CR_TRANS << 16) | Cb);
    Probe->BypMode = 2;
  }
  // v158 showed VALID+ID sticks, while the MASK bit is stripped. Match only
  // the endpoint stream that carries the Wi-Fi device's DMA and MSI writes.
  ELISH_WR32(SMMU_SMR(Probe->BypIdx), SMMU_SMR_VALID | (ELISH_PCIE0_SID + 1));
  Probe->BypS2cr = ELISH_RD32(SMMU_S2CR(Probe->BypIdx));
  Probe->BypSmr = ELISH_RD32(SMMU_SMR(Probe->BypIdx));
  if (Probe->BypSmr != (SMMU_SMR_VALID | (ELISH_PCIE0_SID + 1)) ||
      SMMU_S2CR_TYPE(Probe->BypS2cr) !=
          (Probe->BypMode == 1 ? SMMU_S2CR_BYPASS : SMMU_S2CR_TRANS) ||
      (Probe->BypMode == 2 &&
          ((Probe->BypS2cr & 0xffu) != Cb ||
           Probe->BypCbar != SMMU_CBAR_S1_S2BYPASS))) {
    // Do not leave a partial mapping or an orphaned context-bank change.
    ELISH_WR32(SMMU_SMR(Probe->BypIdx), OldSmr);
    ELISH_WR32(SMMU_S2CR(Probe->BypIdx), OldS2cr);
    if (Probe->BypMode == 2) {
      ELISH_WR32(Gr1 + 4 * Cb, OldCbar);
      ELISH_WR32(CbBase + Cb * PageSize, OldSctlr);
    }
    Probe->BypMode = 0xe5;
  }
}

// v167: PARF BDF-to-SID table (Linux pcie-qcom.c qcom_pcie_config_sid_1_9_0).
// Without it the endpoint's DMA leaves the controller with the base stream
// ID 0x1c00 instead of 0x1c01, so the v160/v162 SMMU rule for 0x1c01 never
// matched and the QCA6390 PBL could not fetch the SBL image over BHI (qcwlan
// log: "MHIDownloadSBL: ERROR - image transfer failed", ERROR_DBG1 = the
// host buffer address).  Entry: BDF [31:16] | SID offset [15:8] | NEXT [7:0],
// indexed by CRC8 (poly 0x07, MSB first) of the big-endian BDF; DT iommu-map:
// RID 0 -> 0x1c00 (offset 0), RID 0x100 -> 0x1c01 (offset 1).
#define PARF_BDF_TO_SID_TABLE    0x2000
#define ELISH_BDF_TO_SID_ENTRIES 256

static unsigned char
ElishCrc8 (const unsigned char *Data, unsigned int Length)
{
  unsigned char Crc = 0;
  unsigned int Index, Bit;

  for (Index = 0; Index < Length; Index++) {
    Crc ^= Data[Index];
    for (Bit = 0; Bit < 8; Bit++) {
      Crc = (Crc & 0x80) ? (unsigned char)((Crc << 1) ^ 0x07) : (unsigned char)(Crc << 1);
    }
  }
  return Crc;
}

static void
ElishPcieBdfToSid (ELISH_PCIE_PROBE *Probe)
{
  static const unsigned short Bdf[2] = { 0x0000, 0x0100 };
  static const unsigned char SidOffset[2] = { 0, 1 };
  unsigned long long Table = ELISH_PCIE0_PARF + PARF_BDF_TO_SID_TABLE;
  unsigned int Index, Map, Val;
  unsigned char Hash, Current, Be[2];

  for (Index = 0; Index < ELISH_BDF_TO_SID_ENTRIES; Index++) {
    ELISH_WR32(Table + 4 * Index, 0);
  }
  for (Map = 0; Map < 2; Map++) {
    Be[0] = (unsigned char)(Bdf[Map] >> 8);
    Be[1] = (unsigned char)Bdf[Map];
    Hash = ElishCrc8(Be, 2);
    Val = ELISH_RD32(Table + 4 * Hash);
    while (Val != 0) {
      Current = Hash++;
      if ((Val & 0xffu) == 0) {
        ELISH_WR32(Table + 4 * Current, Val | Hash);
      }
      Val = ELISH_RD32(Table + 4 * Hash);
    }
    ELISH_WR32(Table + 4 * Hash, ((unsigned int)Bdf[Map] << 16) |
        ((unsigned int)SidOffset[Map] << 8));
    if (Map == 1) {
      Probe->SidHash = Hash;
      Probe->SidEntry = ELISH_RD32(Table + 4 * Hash);
    }
  }
}

static void
ElishPcieProbe (unsigned long long Gcc, unsigned long long North, ELISH_PCIE_PROBE *Probe)
{
  unsigned long long Parf = ELISH_PCIE0_PARF;
  unsigned long long Atu = ELISH_PCIE0_IATU;   // unrolled iATU, outbound region 0
  unsigned int Index;

  for (Index = 0; Index < sizeof(*Probe); Index++) {
    ((unsigned char *)Probe)[Index] = 0;
  }

  // QCA6390 WLAN power-up: PERST asserted, WLAN_EN low 10 ms then high.
  ElishPciePinsInit(North);
  ELISH_UDELAY(10000);
  ELISH_WR32(ELISH_TLMM_IO(North, ELISH_GPIO_WLAN_EN), ELISH_TLMM_IO_OUT);
  ELISH_UDELAY(100000);
  Probe->WakeLevel = ELISH_RD32(ELISH_TLMM_IO(North, ELISH_GPIO_PCIE0_WAKE)) & 1u;

  Probe->GdscBefore = ELISH_RD32(Gcc + ELISH_GCC_PCIE0_GDSCR);
  ELISH_WR32(Gcc + ELISH_GCC_PCIE0_GDSCR, Probe->GdscBefore & ~1u);
  for (Index = 0; Index < 1000; Index++) {
    Probe->Gdsc = ELISH_RD32(Gcc + ELISH_GCC_PCIE0_GDSCR);
    if (Probe->Gdsc & ELISH_GDSC_PWR_ON) {
      break;
    }
    ELISH_UDELAY(1);
  }
  if ((Probe->Gdsc & ELISH_GDSC_PWR_ON) == 0) {
    Probe->Result = 1;
    return;
  }

  ElishPcieClocksOn(Gcc, Probe);
  // cfg_ahb (bit 1) gates PARF/PHY, slv_axi (bit 3) gates DBI: touching
  // either without its clock hangs the NoC, so stop here instead.
  if (Probe->ClkOff & ((1u << 1) | (1u << 3))) {
    Probe->Result = 2;
    return;
  }
  ElishBcrPulse(Gcc + ELISH_GCC_PCIE0_BCR);
  ElishBcrPulse(Gcc + ELISH_GCC_PCIE0_PHY_BCR);

  // qcom_pcie_init_2_7_0.
  ELISH_WR32(Parf + PARF_DEVICE_TYPE, 4u);   // root complex
  Probe->ParfVersion = ELISH_RD32(Parf + PARF_DEVICE_TYPE);
  ELISH_WR32(Parf + PARF_PHY_CTRL, ELISH_RD32(Parf + PARF_PHY_CTRL) & ~1u);
  ELISH_WR32(Parf + PARF_DBI_BASE_ADDR, 0);
  ELISH_WR32(Parf + PARF_SYS_CTRL, ELISH_RD32(Parf + PARF_SYS_CTRL) & ~(1u << 29));
  ELISH_WR32(Parf + PARF_MHI_CLOCK_RESET_CTRL,
      ELISH_RD32(Parf + PARF_MHI_CLOCK_RESET_CTRL) | (1u << 4));
  ELISH_WR32(Parf + PARF_PM_CTRL, ELISH_RD32(Parf + PARF_PM_CTRL) & ~(1u << 5));
  ELISH_WR32(Parf + PARF_AXI_MSTR_WR_ADDR_HALT_V2,
      ELISH_RD32(Parf + PARF_AXI_MSTR_WR_ADDR_HALT_V2) | (1u << 31));
  ELISH_WR32(Parf + PARF_SLV_ADDR_SPACE_SIZE, 0x4000000u);  // DT slv-addr-space-size

  if (ElishPciePhyInit(Probe) != 0) {
    Probe->Result = 3;
    return;
  }

  // Release PERST, start link training, wait up to 1 s for XMLH_LINK_UP.
  ELISH_UDELAY(1000);
  ELISH_WR32(ELISH_TLMM_IO(North, ELISH_GPIO_PCIE0_PERST), ELISH_TLMM_IO_OUT);
  ELISH_UDELAY(1000);
  ELISH_WR32(Parf + PARF_LTSSM, ELISH_RD32(Parf + PARF_LTSSM) | (1u << 8));
  for (Probe->LinkWaitMs = 0; Probe->LinkWaitMs < 1000; Probe->LinkWaitMs++) {
    Probe->Elbi = ELISH_RD32(ELISH_PCIE0_ELBI + ELBI_SYS_STTS);
    if (Probe->Elbi & ELBI_XMLH_LINK_UP) {
      break;
    }
    ELISH_UDELAY(1000);
  }
  Probe->Ltssm = ELISH_RD32(Parf + PARF_LTSSM);
  Probe->RcId = ELISH_RD32(ELISH_PCIE0_DBI);
  Probe->LinkStatus = ELISH_RD32(ELISH_PCIE0_DBI + 0x80);
  if ((Probe->Elbi & ELBI_XMLH_LINK_UP) == 0) {
    Probe->Result = 4;
    return;
  }

  // Root port: bus 0 -> secondary 1, subordinate 1; memory + bus master.
  // iATU region 0: CFG0 (type 4) window 0x60100000-0x601FFFFF -> bus 1.
  ELISH_WR32(ELISH_PCIE0_DBI + 0x18, 0x00010100u);
  ELISH_WR32(ELISH_PCIE0_DBI + 0x04, ELISH_RD32(ELISH_PCIE0_DBI + 0x04) | 0x6u);
  ELISH_WR32(Atu + 0x08, (unsigned int)ELISH_PCIE0_CONF);
  ELISH_WR32(Atu + 0x0c, 0);
  ELISH_WR32(Atu + 0x10, (unsigned int)ELISH_PCIE0_CONF + 0xfffffu);
  ELISH_WR32(Atu + 0x14, 0x01000000u);
  ELISH_WR32(Atu + 0x18, 0);
  ELISH_WR32(Atu + 0x00, 4u);
  ELISH_WR32(Atu + 0x04, 1u << 31);
  ELISH_UDELAY(100000);   // PCIe: 100 ms after link-up before config requests

  Probe->EpId = ELISH_RD32(ELISH_PCIE0_CONF);
  Probe->EpClassRev = ELISH_RD32(ELISH_PCIE0_CONF + 0x08);
  Probe->EpBar0 = ELISH_RD32(ELISH_PCIE0_CONF + 0x10);
  Probe->EpSubsys = ELISH_RD32(ELISH_PCIE0_CONF + 0x2c);
  if (Probe->EpId != 0x110117cbu) {
    Probe->Result = 5;
    return;
  }
  ElishPcieEcamSetup(Probe);
  ElishPcieBdfToSid(Probe);
  ElishSmmuLook(Probe);
  // v161 had this off: every NDIS miniport (WAN, KDNIC, qcwlan) failed with
  // 0xC00000E5 until PPTT was added, so the network stack was tested alone.
  if (ELISH_PCIE_SMMU_BYPASS) {
    ElishSmmuBypassPcie(Probe);
  }
  Probe->Result = 0;
}

// v164: qcwlan stops with NDIS_ERROR_CODE_BAD_VERSION (event 5006), i.e.
// most likely it cannot read the chip's version over BAR0 (ath11k reads
// TCSR_SOC_HW_VERSION at BAR0 + 0x224, MHI registers start at BAR0 + 0).
// These helpers, driven from fastboot (ElishUsbImages.h "getvar:wifi-*"),
// put BAR0 where Windows put it and read it back.  Unused (on purpose) in the
// KernelErrataPatcher build, hence the attribute.
#define ELISH_PCIE0_BAR0         0x63F00000u   // pci.sys' choice (v156 ElishW)
#define ELISH_PCIE0_MEM_BASE     0x60300000u   // DT ranges / ACPI _CRS window
#define ELISH_PCIE0_MEM_LIMIT    0x63FFFFFFu

static void __attribute__((unused))
ElishPcieBarMap (void)
{
  // Root port memory window = the whole _CRS range (1 MB granules), then the
  // endpoint's 64-bit BAR0 and memory decode + bus master on both sides.
  ELISH_WR32(ELISH_PCIE0_DBI + 0x20,
      (ELISH_PCIE0_MEM_LIMIT & 0xfff00000u) | (ELISH_PCIE0_MEM_BASE >> 16));
  ELISH_WR32(ELISH_PCIE0_DBI + 0x04, ELISH_RD32(ELISH_PCIE0_DBI + 0x04) | 0x6u);
  ELISH_WR32(ELISH_PCIE0_CONF + 0x10, ELISH_PCIE0_BAR0);
  ELISH_WR32(ELISH_PCIE0_CONF + 0x14, 0);
  ELISH_WR32(ELISH_PCIE0_CONF + 0x04, ELISH_RD32(ELISH_PCIE0_CONF + 0x04) | 0x6u);
}

// Explicit outbound MEM translation (iATU region 1, 1:1) over the _CRS
// window.  Until v164 nothing programmed it: memory accesses relied on the
// controller passing unmatched AXI addresses through untranslated.
static void __attribute__((unused))
ElishPcieAtuMem (void)
{
  unsigned long long Atu = ELISH_PCIE0_IATU + 0x200;

  ELISH_WR32(Atu + 0x08, ELISH_PCIE0_MEM_BASE);
  ELISH_WR32(Atu + 0x0c, 0);
  ELISH_WR32(Atu + 0x10, ELISH_PCIE0_MEM_LIMIT);
  ELISH_WR32(Atu + 0x14, ELISH_PCIE0_MEM_BASE);
  ELISH_WR32(Atu + 0x18, 0);
  ELISH_WR32(Atu + 0x00, 0);          // type MEM
  ELISH_WR32(Atu + 0x04, 1u << 31);   // enable
}

static void __attribute__((unused))
ElishPcieBarRead (unsigned int Offset, unsigned int *Out, unsigned int Count)
{
  unsigned int Index;

  for (Index = 0; Index < Count; Index++) {
    Out[Index] = ELISH_RD32((unsigned long long)ELISH_PCIE0_BAR0 + Offset + 4 * Index);
  }
}

#endif
