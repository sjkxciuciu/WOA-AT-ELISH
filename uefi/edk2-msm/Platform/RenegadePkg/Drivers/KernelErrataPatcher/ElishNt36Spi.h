/** @file

  elish (Xiaomi Pad 5 Pro, SM8250) NT36523 touch controller access over the
  QUPv3 wrapper 0 serial engine 4 SPI bus, by direct register access.

  Shared, unmodified, by the UEFI KernelErrataPatcher (physical addresses,
  before ExitBootServices) and the Windows ElishSpiProbe driver (mapped virtual
  addresses).  The includer defines:

    ELISH_RD32(Address)          32-bit MMIO read
    ELISH_WR32(Address, Value)   32-bit MMIO write
    ELISH_UDELAY(Microseconds)   busy wait

  Wiring (MiCode kernel_devicetree elish-r-oss, elish-sm8250.dtsi):
    SE4 SPI at 0x990000, gpio8/9/10 = qup4 MISO/MOSI/CLK, gpio11 = qup4 CS0,
    gpio39 = touch IRQ (falling), gpio33 = touch reset (left as input, pull-up,
    exactly like Android's ts_active state).  SPI mode 0, 8 bits, <= 19.2 MHz.

  GENI programming follows Linux drivers/spi/spi-geni-qcom.c and
  drivers/soc/qcom/qcom-geni-se.c (v6.12) in FIFO mode, polled, with the SE
  interrupt line left disabled.  NT36523 framing follows the Novatek SPI
  driver: a write sends addr|0x80 then data; a read sends addr&0x7F and
  returns data from the third received byte on.

**/

#ifndef ELISH_NT36_SPI_H_
#define ELISH_NT36_SPI_H_

#define ELISH_GCC_BASE           0x00100000ULL
#define ELISH_SE4_BASE           0x00990000ULL
#define ELISH_TLMM_SOUTH_BASE    0x0F500000ULL
#define ELISH_TLMM_NORTH_BASE    0x0F900000ULL

// GCC (Linux gcc-sm8250.c).  All five branches are voted in 0x52008.
#define ELISH_GCC_VOTE           0x52008
#define ELISH_GCC_VOTE_BITS      ((1u << 6) | (1u << 7) | (1u << 8) | (1u << 9) | (1u << 14))
#define ELISH_GCC_S4_CMD_RCGR    0x174d0
#define ELISH_GCC_S4_CFG_RCGR    0x174d4
#define ELISH_CBCR_CLK_OFF       (1u << 31)
#define ELISH_CBCR_HW_CTL        (1u << 1)

// TLMM: one 0x1000 block per GPIO; ctl at +0, io at +4.
#define ELISH_TLMM_CTL(Base, Gpio)  ((Base) + 0x1000ULL * (Gpio))
#define ELISH_TLMM_IO(Base, Gpio)   ((Base) + 0x1000ULL * (Gpio) + 4)
// ctl: pull[1:0], function[5:2], drive strength ((mA / 2) - 1)[8:6], OE[9].
#define ELISH_TLMM_QUP4_6MA      ((1u << 2) | (2u << 6))
#define ELISH_TLMM_GPIO_IN_PU    (3u)

// GENI common (Linux geni-se.h / qcom-geni-se.c).
#define GENI_FORCE_DEFAULT_REG   0x20
#define GENI_OUTPUT_CTRL         0x24
#define GENI_CGC_CTRL            0x28
#define SE_GENI_STATUS           0x40
#define GENI_SER_M_CLK_CFG       0x48
#define GENI_IF_DISABLE_RO       0x64
#define GENI_FW_REVISION_RO      0x68
#define SE_GENI_CLK_SEL          0x7c
#define SE_GENI_BYTE_GRAN        0x254
#define SE_GENI_DMA_MODE_EN      0x258
#define SE_GENI_TX_PACKING_CFG0  0x260
#define SE_GENI_TX_PACKING_CFG1  0x264
#define SE_GENI_RX_PACKING_CFG0  0x284
#define SE_GENI_RX_PACKING_CFG1  0x288
#define SE_GENI_M_CMD0           0x600
#define SE_GENI_M_IRQ_STATUS     0x610
#define SE_GENI_M_IRQ_EN         0x614
#define SE_GENI_M_IRQ_CLEAR      0x618
#define SE_GENI_S_IRQ_CLEAR      0x648
#define SE_GENI_TX_FIFOn         0x700
#define SE_GENI_RX_FIFOn         0x780
#define SE_GENI_RX_FIFO_STATUS   0x804
#define SE_GENI_RX_WATERMARK_REG 0x810
#define SE_GENI_RX_RFR_WATERMARK_REG 0x814
#define SE_DMA_TX_IRQ_CLR        0xc44
#define SE_DMA_RX_IRQ_CLR        0xd44
#define SE_GSI_EVENT_EN          0xe18
#define SE_IRQ_EN                0xe1c
#define SE_HW_PARAM_0            0xe24
#define SE_DMA_GENERAL_CFG       0xe30

#define M_CMD_DONE_EN            (1u << 0)
#define M_COMMON_ERRORS          (0x3eu)            // overrun..abort, bits 1-5
#define M_RX_FIFO_WATERMARK_EN   (1u << 26)
#define M_RX_FIFO_LAST_EN        (1u << 27)
#define M_TX_FIFO_WATERMARK_EN   (1u << 30)
#define RX_FIFO_WC_MSK           0x1ffffffu

// SPI (Linux spi-geni-qcom.c).
#define SE_SPI_CPHA              0x224
#define SE_SPI_LOOPBACK          0x22c
#define SE_SPI_CPOL              0x230
#define SE_SPI_DEMUX_OUTPUT_INV  0x24c
#define SE_SPI_DEMUX_SEL         0x250
#define SE_SPI_TRANS_CFG         0x25c
#define SE_SPI_WORD_LEN          0x268
#define SE_SPI_TX_TRANS_LEN      0x26c
#define SE_SPI_RX_TRANS_LEN      0x270
// v151: SPI_TX_RX (7) shifts out TX_TRANS_LEN bytes and only then clocks in
// RX_TRANS_LEN more (v150: every read came back n bytes late and the
// loopback read all zeros).  A simultaneous transfer is SPI_FULL_DUPLEX, as
// Linux spi-geni uses when both tx_buf and rx_buf are set.
#define SPI_FULL_DUPLEX          3u
#define SPI_TX_RX                7u
#define SPI_CS_ASSERT            8u
#define SPI_CS_DEASSERT          9u
#define SPI_FRAGMENTATION        (1u << 2)
#define CS_TOGGLE                (1u << 1)
#define GENI_SE_SPI              1u

// Novatek NT36523 (Linux/Xiaomi nt36xxx SPI driver; elish DT addresses).
#define NT36_CHIP_VER_TRIM_ADDR  0x3F004u
#define NT36_CHIP_VER_TRIM_OLD_ADDR 0x1F64Eu
#define NT36_SWRST_N8_ADDR       0x03F0FEu
#define NT36_SPI_RD_FAST_ADDR    0x03F310u
#define NT36_BOOTLOADER_RESET    0x69u
#define NT36_ENG_RST_ADDR        0x7FFF80u
#define NT36_ENG_RESET           0x5Au

#define ELISH_MAX_XFER           16u

typedef struct {
  unsigned int  Result;        // 0 = chip answered, otherwise first failing step
  unsigned int  GccCfgRcgr;    // S4 RCG configuration found
  unsigned int  ClkOff;        // bit n: branch n of {m_ahb, s_ahb, core, core2x, s4} still off
  unsigned int  PinsBefore;    // gpio8 ctl | gpio11 ctl << 10 | gpio39 ctl << 20 before setup
  unsigned int  FwRevision;    // GENI_FW_REVISION_RO (protocol in bits 15:8, 1 = SPI)
  unsigned int  IfDisable;     // GENI_IF_DISABLE_RO (bit 0 = FIFO mode disabled)
  unsigned int  HwParam0;      // SE_HW_PARAM_0 (FIFO depth 21:16, width 29:24)
  unsigned int  LastIrq;       // M_IRQ_STATUS of the last command
  unsigned int  Irq39;         // gpio39 input level after the probe
  unsigned char IdPlain[6];    // CHIP_VER_TRIM without any reset
  unsigned char IdAfterReset[6]; // CHIP_VER_TRIM after a bootloader (MCU only) reset
  // v142, ElishNt36EngProbe: the vendor nvt_ts_probe sequence.
  unsigned int  EngResult;     // 0 = done, otherwise failing step
  unsigned char RawEng[8];     // all 8 received bytes of the 0x3F004 read
  unsigned char IdOld[6];      // CHIP_VER_TRIM_OLD_ADDR (0x1F64E) after the same resets
  // v144: RX FIFO words found before a transfer started (stale) and left over
  // after its CMD_DONE (extra), summed over all transfers; both are discarded.
  unsigned int  StaleWords;
  unsigned int  ExtraWords;
} ELISH_NT36_PROBE;

// Bit n set: branch n of {m_ahb, s_ahb, core, core2x, s4} reports CLK_OFF.
// v141: a branch under hardware clock gating (HW_CTL, CBCR bit 1) may read
// CLK_OFF while idle -- s_ahb (0x17008) is configured that way and v140 failed
// on it -- so, like Linux clk_branch, such branches are not checked.
static unsigned int
ElishClockOffMask (unsigned long long Gcc)
{
  static const unsigned int Cbcr[] = { 0x17004, 0x17008, 0x23000, 0x23008, 0x174cc };
  unsigned int Index, Value, Mask = 0;

  for (Index = 0; Index < sizeof(Cbcr) / sizeof(Cbcr[0]); Index++) {
    Value = ELISH_RD32(Gcc + Cbcr[Index]);
    if ((Value & ELISH_CBCR_HW_CTL) == 0 && (Value & ELISH_CBCR_CLK_OFF) != 0) {
      Mask |= 1u << Index;
    }
  }
  return Mask;
}

static int
ElishClocksOn (unsigned long long Gcc, ELISH_NT36_PROBE *Probe)
{
  unsigned int Wait;

  ELISH_WR32(Gcc + ELISH_GCC_VOTE, ELISH_RD32(Gcc + ELISH_GCC_VOTE) | ELISH_GCC_VOTE_BITS);
  for (Wait = 0; Wait < 1000; Wait++) {
    Probe->ClkOff = ElishClockOffMask(Gcc);
    if (Probe->ClkOff == 0) {
      break;
    }
    ELISH_UDELAY(1);
  }

  // The S4 serial clock must come from TCXO (19.2 MHz) undivided.  Only touch
  // the RCG when it is not already in that reset-default state.
  Probe->GccCfgRcgr = ELISH_RD32(Gcc + ELISH_GCC_S4_CFG_RCGR);
  if ((Probe->GccCfgRcgr & 0x371f) != 0 && Probe->ClkOff == 0) {
    ELISH_WR32(Gcc + ELISH_GCC_S4_CFG_RCGR, Probe->GccCfgRcgr & ~0x371fu);
    ELISH_WR32(Gcc + ELISH_GCC_S4_CMD_RCGR, ELISH_RD32(Gcc + ELISH_GCC_S4_CMD_RCGR) | 1u);
    for (Wait = 0; Wait < 1000 && (ELISH_RD32(Gcc + ELISH_GCC_S4_CMD_RCGR) & 1u); Wait++) {
      ELISH_UDELAY(1);
    }
  }

  return Probe->ClkOff == 0 ? 0 : 1;
}

static void
ElishPinsInit (unsigned long long North, unsigned long long South, ELISH_NT36_PROBE *Probe)
{
  unsigned int Gpio;

  Probe->PinsBefore = (ELISH_RD32(ELISH_TLMM_CTL(North, 8)) & 0x3ff) |
      ((ELISH_RD32(ELISH_TLMM_CTL(North, 11)) & 0x3ff) << 10) |
      ((ELISH_RD32(ELISH_TLMM_CTL(South, 39)) & 0x3ff) << 20);
  for (Gpio = 8; Gpio <= 11; Gpio++) {
    ELISH_WR32(ELISH_TLMM_CTL(North, Gpio), ELISH_TLMM_QUP4_6MA);
  }
  ELISH_WR32(ELISH_TLMM_CTL(South, 33), ELISH_TLMM_GPIO_IN_PU);
  ELISH_WR32(ELISH_TLMM_CTL(South, 39), ELISH_TLMM_GPIO_IN_PU);
}

static unsigned int
ElishGeniCommand (unsigned long long Se, unsigned int Opcode, unsigned int Params)
{
  unsigned int Wait, Irq = 0;

  ELISH_WR32(Se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
  ELISH_WR32(Se + SE_GENI_M_CMD0, (Opcode << 27) | (Params & 0x7ffffffu));
  for (Wait = 0; Wait < 10000; Wait++) {
    Irq = ELISH_RD32(Se + SE_GENI_M_IRQ_STATUS);
    if (Irq & M_CMD_DONE_EN) {
      break;
    }
    ELISH_UDELAY(1);
  }
  ELISH_WR32(Se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
  return Irq;
}

static int
ElishGeniInit (unsigned long long Se, ELISH_NT36_PROBE *Probe)
{
  unsigned int Depth;

  Probe->FwRevision = ELISH_RD32(Se + GENI_FW_REVISION_RO);
  Probe->IfDisable = ELISH_RD32(Se + GENI_IF_DISABLE_RO);
  Probe->HwParam0 = ELISH_RD32(Se + SE_HW_PARAM_0);
  if (((Probe->FwRevision >> 8) & 0xff) != GENI_SE_SPI) {
    return 1;
  }
  Depth = (Probe->HwParam0 >> 16) & 0x3f;
  if (Depth < 4) {
    Depth = 4;
  }

  // geni_se_init() + FIFO mode, but with the SE interrupt line off: polled.
  ELISH_WR32(Se + SE_GSI_EVENT_EN, 0);
  ELISH_WR32(Se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
  ELISH_WR32(Se + SE_GENI_S_IRQ_CLEAR, 0xffffffffu);
  ELISH_WR32(Se + SE_DMA_TX_IRQ_CLR, 0xffffffffu);
  ELISH_WR32(Se + SE_DMA_RX_IRQ_CLR, 0xffffffffu);
  ELISH_WR32(Se + SE_IRQ_EN, 0);
  ELISH_WR32(Se + GENI_CGC_CTRL, ELISH_RD32(Se + GENI_CGC_CTRL) | 0x7fu);
  ELISH_WR32(Se + SE_DMA_GENERAL_CFG, ELISH_RD32(Se + SE_DMA_GENERAL_CFG) | 0xfu);
  ELISH_WR32(Se + GENI_OUTPUT_CTRL, 0x7fu);
  ELISH_WR32(Se + GENI_FORCE_DEFAULT_REG, 1u);
  ELISH_WR32(Se + SE_GENI_DMA_MODE_EN, ELISH_RD32(Se + SE_GENI_DMA_MODE_EN) & ~1u);
  ELISH_WR32(Se + SE_GENI_RX_WATERMARK_REG, Depth - 3);
  ELISH_WR32(Se + SE_GENI_RX_RFR_WATERMARK_REG, Depth - 2);
  ELISH_WR32(Se + SE_GENI_M_IRQ_EN, ELISH_RD32(Se + SE_GENI_M_IRQ_EN) | M_CMD_DONE_EN |
      M_COMMON_ERRORS | M_RX_FIFO_WATERMARK_EN | M_RX_FIFO_LAST_EN | M_TX_FIFO_WATERMARK_EN);

  // 8-bit words, four per 32-bit FIFO entry, MSB first: geni_se_config_packing
  // (bpw 8, pack_words 4, msb_to_lsb) computes these vectors.
  ELISH_WR32(Se + SE_GENI_TX_PACKING_CFG0, 0x7f8feu);
  ELISH_WR32(Se + SE_GENI_TX_PACKING_CFG1, 0xffefeu);
  ELISH_WR32(Se + SE_GENI_RX_PACKING_CFG0, 0x7f8feu);
  ELISH_WR32(Se + SE_GENI_RX_PACKING_CFG1, 0xffefeu);
  ELISH_WR32(Se + SE_GENI_BYTE_GRAN, 0);
  ELISH_WR32(Se + SE_SPI_WORD_LEN, 8 - 4);

  // Mode 0, CS0, no loopback, chip select driven by explicit commands.
  ELISH_WR32(Se + SE_SPI_LOOPBACK, 0);
  ELISH_WR32(Se + SE_SPI_DEMUX_SEL, 0);
  ELISH_WR32(Se + SE_SPI_CPHA, 0);
  ELISH_WR32(Se + SE_SPI_CPOL, 0);
  ELISH_WR32(Se + SE_SPI_DEMUX_OUTPUT_INV, 0);
  ELISH_WR32(Se + SE_SPI_TRANS_CFG, ELISH_RD32(Se + SE_SPI_TRANS_CFG) & ~CS_TOGGLE);

  // 19.2 MHz / 4 = 4.8 MHz (2.4 MHz if this QUP oversamples by 2).
  ELISH_WR32(Se + SE_GENI_CLK_SEL, 0);
  ELISH_WR32(Se + GENI_SER_M_CLK_CFG, (4u << 4) | 1u);
  return 0;
}

// v144: v143's E3 began with the last FIFO word of E1, as if words were left
// in the RX FIFO between transfers.  Read out and count whatever is there.
static unsigned int
ElishGeniDrainRx (unsigned long long Se)
{
  unsigned int Count, Drained = 0, Round;

  for (Round = 0; Round < 8; Round++) {
    Count = ELISH_RD32(Se + SE_GENI_RX_FIFO_STATUS) & RX_FIFO_WC_MSK;
    if (Count == 0) {
      break;
    }
    while (Count-- > 0) {
      (void)ELISH_RD32(Se + SE_GENI_RX_FIFOn);
      Drained++;
    }
  }
  return Drained;
}

static int
ElishSpiTransfer (unsigned long long Se, const unsigned char *Tx, unsigned char *Rx,
    unsigned int Length, ELISH_NT36_PROBE *Probe)
{
  unsigned int Index, Got = 0, Idle = 0, Word, Count;

  if (Length == 0 || Length > ELISH_MAX_XFER) {
    return 1;
  }

  Probe->StaleWords += ElishGeniDrainRx(Se);
  Probe->LastIrq = ElishGeniCommand(Se, SPI_CS_ASSERT, 0);
  if ((Probe->LastIrq & M_CMD_DONE_EN) == 0) {
    return 2;
  }

  ELISH_WR32(Se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
  ELISH_WR32(Se + SE_SPI_TX_TRANS_LEN, Length);
  ELISH_WR32(Se + SE_SPI_RX_TRANS_LEN, Length);
  ELISH_WR32(Se + SE_GENI_M_CMD0, (SPI_FULL_DUPLEX << 27) | SPI_FRAGMENTATION);
  for (Index = 0; Index < Length; Index += 4) {
    Word = 0;
    for (Count = 0; Count < 4 && Index + Count < Length; Count++) {
      Word |= (unsigned int)Tx[Index + Count] << (8 * Count);
    }
    ELISH_WR32(Se + SE_GENI_TX_FIFOn, Word);
  }

  while (Got < Length && Idle < 20000) {
    Count = ELISH_RD32(Se + SE_GENI_RX_FIFO_STATUS) & RX_FIFO_WC_MSK;
    if (Count == 0) {
      Idle++;
      ELISH_UDELAY(1);
      continue;
    }
    while (Count-- > 0) {
      Word = ELISH_RD32(Se + SE_GENI_RX_FIFOn);
      for (Index = 0; Index < 4 && Got < Length; Index++) {
        Rx[Got++] = (unsigned char)(Word >> (8 * Index));
      }
    }
  }

  for (Idle = 0; Idle < 10000; Idle++) {
    Probe->LastIrq = ELISH_RD32(Se + SE_GENI_M_IRQ_STATUS);
    if (Probe->LastIrq & M_CMD_DONE_EN) {
      break;
    }
    ELISH_UDELAY(1);
  }
  ELISH_WR32(Se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
  Probe->ExtraWords += ElishGeniDrainRx(Se);
  ElishGeniCommand(Se, SPI_CS_DEASSERT, 0);
  return Got == Length ? 0 : 3;
}

static int
ElishNt36Write (unsigned long long Se, const unsigned char *Buffer, unsigned int Length,
    ELISH_NT36_PROBE *Probe)
{
  unsigned char Tx[ELISH_MAX_XFER], Rx[ELISH_MAX_XFER];
  unsigned int Index;

  for (Index = 0; Index < Length && Index < ELISH_MAX_XFER; Index++) {
    Tx[Index] = Buffer[Index];
  }
  Tx[0] |= 0x80;
  return ElishSpiTransfer(Se, Tx, Rx, Length, Probe);
}

static int
ElishNt36SetPage (unsigned long long Se, unsigned int Address, ELISH_NT36_PROBE *Probe)
{
  unsigned char Buffer[3];

  Buffer[0] = 0xff;
  Buffer[1] = (unsigned char)((Address >> 15) & 0xff);
  Buffer[2] = (unsigned char)((Address >> 7) & 0xff);
  return ElishNt36Write(Se, Buffer, 3, Probe);
}

static int
ElishNt36WriteAddress (unsigned long long Se, unsigned int Address, unsigned char Value,
    ELISH_NT36_PROBE *Probe)
{
  unsigned char Buffer[2];
  int Status = ElishNt36SetPage(Se, Address, Probe);

  if (Status != 0) {
    return Status;
  }
  Buffer[0] = (unsigned char)(Address & 0x7f);
  Buffer[1] = Value;
  return ElishNt36Write(Se, Buffer, 2, Probe);
}

// CTP_SPI_READ of 7 bytes (address + 6) at Address: 8 bytes on the wire,
// data from the third received byte.  Raw, when not NULL, gets all 8.
static int
ElishNt36ReadTrim (unsigned long long Se, unsigned int Address, unsigned char *Id,
    unsigned char *Raw, ELISH_NT36_PROBE *Probe)
{
  unsigned char Tx[8] = { 0 }, Rx[8] = { 0 };
  unsigned int Index;
  int Status = ElishNt36SetPage(Se, Address, Probe);

  if (Status != 0) {
    return Status;
  }
  Tx[0] = (unsigned char)(Address & 0x7f);
  Status = ElishSpiTransfer(Se, Tx, Rx, 8, Probe);
  for (Index = 0; Index < 6; Index++) {
    Id[Index] = Rx[Index + 2];
  }
  if (Raw != 0) {
    for (Index = 0; Index < 8; Index++) {
      Raw[Index] = Rx[Index];
    }
  }
  return Status;
}

static int
ElishNt36ReadChipId (unsigned long long Se, unsigned char *Id, ELISH_NT36_PROBE *Probe)
{
  return ElishNt36ReadTrim(Se, NT36_CHIP_VER_TRIM_ADDR, Id, 0, Probe);
}

// nvt_bootloader_reset(): MCU-only reset, then disable SPI_RD_FAST.
static int
ElishNt36BootloaderReset (unsigned long long Se, ELISH_NT36_PROBE *Probe)
{
  if (ElishNt36WriteAddress(Se, NT36_SWRST_N8_ADDR, NT36_BOOTLOADER_RESET, Probe) != 0) {
    return 1;
  }
  ELISH_UDELAY(5000);
  return ElishNt36WriteAddress(Se, NT36_SPI_RD_FAST_ADDR, 0, Probe) != 0 ? 2 : 0;
}

// v142: the vendor sequence from Xiaomi elish-r-oss nt36xxx.c nvt_ts_probe():
// nvt_eng_reset() (0x5A to 0x7FFF80, 1 ms) + 10 ms, then
// nvt_ts_check_chip_ver_trim(): bootloader reset, set page, read 7 bytes;
// and the same at CHIP_VER_TRIM_OLD_ADDR.  Android does the engineering reset
// on every boot with the panel lit; callers still run it after the plain
// probe has been reported, in case it disturbs the display.
static void
ElishNt36EngProbe (unsigned long long Se, ELISH_NT36_PROBE *Probe)
{
  unsigned char Id[6];

  if (ElishNt36WriteAddress(Se, NT36_ENG_RST_ADDR, NT36_ENG_RESET, Probe) != 0) {
    Probe->EngResult = 1;
    return;
  }
  ELISH_UDELAY(1000 + 10000);
  if (ElishNt36BootloaderReset(Se, Probe) != 0) {
    Probe->EngResult = 2;
    return;
  }
  // The ID is RawEng[2..7]; Id only satisfies the helper's signature.
  if (ElishNt36ReadTrim(Se, NT36_CHIP_VER_TRIM_ADDR, Id, Probe->RawEng, Probe) != 0) {
    Probe->EngResult = 3;
    return;
  }
  if (ElishNt36BootloaderReset(Se, Probe) != 0) {
    Probe->EngResult = 4;
    return;
  }
  if (ElishNt36ReadTrim(Se, NT36_CHIP_VER_TRIM_OLD_ADDR, Probe->IdOld, 0, Probe) != 0) {
    Probe->EngResult = 5;
    return;
  }
  Probe->EngResult = 0;
}

// v143 controlled experiments.  v142 showed the vendor sequence (eng reset,
// bootloader reset) completes yet 0x3F004 still reads 00 00 02 00 AA AA, not
// the NT36523 trim ID {xx FF FF 23 65 03}; elish builds exactly that
// driver (CONFIG_TOUCHSCREEN_NT36523_HOSTDL_SPI), so the wire protocol is
// suspect.  Each experiment changes one variable against E1.
typedef struct {
  unsigned int  Failed;        // bit n: experiment n+1 had a transfer error
  unsigned char E1[8];         // mode 0, 4.8 MHz, page 0x3F004, offset 0x04 (baseline)
  unsigned char E2[8];         // same, but page 0x00000: identical to E1 => set_page ineffective
  unsigned char E3[16];        // page 0x3F000, offset 0x00, 14 data bytes
  unsigned char E4[8];         // E1 in SPI mode 1 (CPHA=1)
  unsigned char E5[8];         // E1 in SPI mode 3 (CPOL=1, CPHA=1)
  unsigned char E6[8];         // E1 in mode 0 at 19.2 MHz / 16 = 1.2 MHz
  // v144: repeats, each with the RX FIFO drained around every transfer.
  unsigned char E7[8];         // E1 again: must equal E1 if reads are stable
  unsigned char E8[16];        // E3 again: E8[6..9] must equal E7[2..5] (same 0x3F004..)
  unsigned int  Stale[8];      // Probe->StaleWords after experiment n+1 (cumulative)
  unsigned int  Extra[8];      // Probe->ExtraWords after experiment n+1 (cumulative)
} ELISH_NT36_EXPERIMENTS;

static int
ElishNt36ReadRaw (unsigned long long Se, unsigned int Page, unsigned int Offset,
    unsigned char *Raw, unsigned int Length, ELISH_NT36_PROBE *Probe)
{
  unsigned char Tx[ELISH_MAX_XFER] = { 0 };
  int Status = ElishNt36SetPage(Se, Page, Probe);

  if (Status != 0) {
    return Status;
  }
  Tx[0] = (unsigned char)(Offset & 0x7f);
  return ElishSpiTransfer(Se, Tx, Raw, Length, Probe);
}

static void
ElishSpiMode (unsigned long long Se, unsigned int Cpol, unsigned int Cpha, unsigned int Divider)
{
  // Linux spi-geni-qcom: CPOL is BIT(2) of SE_SPI_CPOL, CPHA BIT(0) of SE_SPI_CPHA.
  ELISH_WR32(Se + SE_SPI_CPOL, Cpol ? (1u << 2) : 0);
  ELISH_WR32(Se + SE_SPI_CPHA, Cpha ? 1u : 0);
  ELISH_WR32(Se + GENI_SER_M_CLK_CFG, (Divider << 4) | 1u);
}

static void
ElishNt36Experiments (unsigned long long Se, ELISH_NT36_EXPERIMENTS *Ex, ELISH_NT36_PROBE *Probe)
{
  unsigned int Index;

  for (Index = 0; Index < sizeof(*Ex); Index++) {
    ((unsigned char *)Ex)[Index] = 0;
  }
  ElishSpiMode(Se, 0, 0, 4);
  ElishNt36BootloaderReset(Se, Probe);
  if (ElishNt36ReadRaw(Se, NT36_CHIP_VER_TRIM_ADDR, 0x04, Ex->E1, 8, Probe) != 0) {
    Ex->Failed |= 1u << 0;
  }
  Ex->Stale[0] = Probe->StaleWords;
  Ex->Extra[0] = Probe->ExtraWords;
  if (ElishNt36ReadRaw(Se, 0x00000, 0x04, Ex->E2, 8, Probe) != 0) {
    Ex->Failed |= 1u << 1;
  }
  Ex->Stale[1] = Probe->StaleWords;
  Ex->Extra[1] = Probe->ExtraWords;
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x00, Ex->E3, 16, Probe) != 0) {
    Ex->Failed |= 1u << 2;
  }
  Ex->Stale[2] = Probe->StaleWords;
  Ex->Extra[2] = Probe->ExtraWords;
  ElishSpiMode(Se, 0, 1, 4);
  if (ElishNt36ReadRaw(Se, NT36_CHIP_VER_TRIM_ADDR, 0x04, Ex->E4, 8, Probe) != 0) {
    Ex->Failed |= 1u << 3;
  }
  Ex->Stale[3] = Probe->StaleWords;
  Ex->Extra[3] = Probe->ExtraWords;
  ElishSpiMode(Se, 1, 1, 4);
  if (ElishNt36ReadRaw(Se, NT36_CHIP_VER_TRIM_ADDR, 0x04, Ex->E5, 8, Probe) != 0) {
    Ex->Failed |= 1u << 4;
  }
  Ex->Stale[4] = Probe->StaleWords;
  Ex->Extra[4] = Probe->ExtraWords;
  ElishSpiMode(Se, 0, 0, 16);
  if (ElishNt36ReadRaw(Se, NT36_CHIP_VER_TRIM_ADDR, 0x04, Ex->E6, 8, Probe) != 0) {
    Ex->Failed |= 1u << 5;
  }
  Ex->Stale[5] = Probe->StaleWords;
  Ex->Extra[5] = Probe->ExtraWords;
  ElishSpiMode(Se, 0, 0, 4);
  if (ElishNt36ReadRaw(Se, NT36_CHIP_VER_TRIM_ADDR, 0x04, Ex->E7, 8, Probe) != 0) {
    Ex->Failed |= 1u << 6;
  }
  Ex->Stale[6] = Probe->StaleWords;
  Ex->Extra[6] = Probe->ExtraWords;
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x00, Ex->E8, 16, Probe) != 0) {
    Ex->Failed |= 1u << 7;
  }
  Ex->Stale[7] = Probe->StaleWords;
  Ex->Extra[7] = Probe->ExtraWords;
}

// v149: v148 ruled out stale RX words (stale=0 extra=0) and showed E1 (8 bytes
// at offset 4) and E3 (16 bytes at offset 0) carry one byte stream,
// [10 00 00 00] 02 00 AA AA 55 55 00 00..., E3 missing the first word.  Either
// the chip ignores the in-page offset or our 16-byte transfers lose a word.
// L8/L16 run through the GENI internal loopback (SE_SPI_LOOPBACK = 1, the
// chip is not involved in the data): RX must equal TX byte for byte.  The
// sweeps then vary only the length (offset 4) or only the offset (8 bytes)
// at page 0x3F000.  Every first byte is < 0x80, so the chip only sees reads.
typedef struct {
  unsigned int  Failed;        // bit n: step n had a transfer error
  unsigned char L8[8];         // loopback of 01 23 45 67 89 AB CD EF
  unsigned char L16[16];       // loopback of 01 23 .. EF 10 32 54 76 98 BA DC FE
  unsigned char Len4[4];       // offset 0x04, 4 bytes
  unsigned char Len12[12];     // offset 0x04, 12 bytes
  unsigned char Len16[16];     // offset 0x04, 16 bytes
  unsigned char Off0[8];       // offset 0x00, 8 bytes
  unsigned char Off8[8];       // offset 0x08, 8 bytes
  unsigned char Off40[8];      // offset 0x40, 8 bytes
} ELISH_NT36_SWEEP;

static void
ElishNt36Sweep (unsigned long long Se, ELISH_NT36_SWEEP *Sw, ELISH_NT36_PROBE *Probe)
{
  static const unsigned char Pattern[16] = {
    0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
    0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE
  };
  unsigned int Index;

  for (Index = 0; Index < sizeof(*Sw); Index++) {
    ((unsigned char *)Sw)[Index] = 0;
  }
  ElishSpiMode(Se, 0, 0, 4);
  ELISH_WR32(Se + SE_SPI_LOOPBACK, 1u);
  if (ElishSpiTransfer(Se, Pattern, Sw->L8, 8, Probe) != 0) {
    Sw->Failed |= 1u << 0;
  }
  if (ElishSpiTransfer(Se, Pattern, Sw->L16, 16, Probe) != 0) {
    Sw->Failed |= 1u << 1;
  }
  ELISH_WR32(Se + SE_SPI_LOOPBACK, 0);

  ElishNt36BootloaderReset(Se, Probe);
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x04, Sw->Len4, 4, Probe) != 0) {
    Sw->Failed |= 1u << 2;
  }
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x04, Sw->Len12, 12, Probe) != 0) {
    Sw->Failed |= 1u << 3;
  }
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x04, Sw->Len16, 16, Probe) != 0) {
    Sw->Failed |= 1u << 4;
  }
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x00, Sw->Off0, 8, Probe) != 0) {
    Sw->Failed |= 1u << 5;
  }
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x08, Sw->Off8, 8, Probe) != 0) {
    Sw->Failed |= 1u << 6;
  }
  if (ElishNt36ReadRaw(Se, 0x3F000, 0x40, Sw->Off40, 8, Probe) != 0) {
    Sw->Failed |= 1u << 7;
  }
}

// Full probe.  Gcc/North/South may be 0 to skip clock or pin setup (Windows
// relies on UEFI having done it and only reports the state).
static void
ElishNt36Probe (unsigned long long Gcc, unsigned long long North, unsigned long long South,
    unsigned long long Se, ELISH_NT36_PROBE *Probe)
{
  unsigned int Index;

  for (Index = 0; Index < sizeof(*Probe); Index++) {
    ((unsigned char *)Probe)[Index] = 0;
  }
  if (Gcc != 0 && ElishClocksOn(Gcc, Probe) != 0) {
    Probe->Result = 1;
    return;
  }
  if (North != 0 && South != 0) {
    ElishPinsInit(North, South, Probe);
  }
  if (ElishGeniInit(Se, Probe) != 0) {
    Probe->Result = 2;
    return;
  }
  if (ElishNt36ReadChipId(Se, Probe->IdPlain, Probe) != 0) {
    Probe->Result = 3;
    return;
  }

  // Bootloader reset restarts only the touch MCU; the display part of the
  // TDDI is unaffected.  The engineering reset (0x7FFF80) is deliberately not
  // used because it may reset the display that shows these results.
  if (ElishNt36WriteAddress(Se, NT36_SWRST_N8_ADDR, NT36_BOOTLOADER_RESET, Probe) != 0) {
    Probe->Result = 4;
    return;
  }
  ELISH_UDELAY(5000);
  if (ElishNt36WriteAddress(Se, NT36_SPI_RD_FAST_ADDR, 0, Probe) != 0) {
    Probe->Result = 5;
    return;
  }
  if (ElishNt36ReadChipId(Se, Probe->IdAfterReset, Probe) != 0) {
    Probe->Result = 6;
    return;
  }
  if (South != 0) {
    Probe->Irq39 = ELISH_RD32(ELISH_TLMM_IO(South, 39)) & 1u;
  }
  Probe->Result = 0;
}

#endif
