/** @file

  elish (Xiaomi Pad 5 Pro, SM8250) QCA6390 Bluetooth bring-up probe: power the
  BT side (BT_EN), run QUPv3 wrapper 0 serial engine 6 as a 115200 8N1 UART
  and exchange a few HCI commands, by direct register access.  Include after
  ElishNt36Spi.h (shares its GENI/GCC/TLMM definitions and ELISH_* accessors).

  Wiring (elish runtime DT): SE6 UART at 0x998000, gpio16 CTS, gpio17 RTS,
  gpio18 TX, gpio19 RX (function qup6 = 1, NORTH tile); BT_EN gpio21,
  SW_CTRL gpio124.  GENI UART programming follows Linux qcom_geni_serial.c
  (v6.12) in FIFO mode, polled; clocks follow gcc-sm8250.c.

**/

#ifndef ELISH_BT_UART_H_
#define ELISH_BT_UART_H_

#define ELISH_SE6_BASE           0x00998000ULL
#define ELISH_QUP0_WRAPPER_BASE  0x009C0000ULL

// GCC: wrap0 s6 branch is voted in 0x52008 BIT(16); its RCG at 0x17730
// (CMD +0, CFG +4, M +8, N +0xC, D +0x10).
#define ELISH_GCC_VOTE_S6        (1u << 16)
#define ELISH_GCC_S6_CBCR        0x1772c
#define ELISH_GCC_S6_RCG         0x17730
// 7.3728 MHz = GPLL0_OUT_EVEN (300 MHz, parent 6) * 384 / 15625, dual edge.
#define ELISH_S6_RCG_CFG         ((6u << 8) | (2u << 12) | 1u)
#define ELISH_S6_RCG_M           384u
#define ELISH_S6_RCG_N           15625u
#define ELISH_S6_HZ              7372800u

#define ELISH_GPIO_BT_EN         21u
#define ELISH_GPIO_BT_SW_CTRL    124u
#define ELISH_TLMM_OE            (1u << 9)
#define ELISH_TLMM_IO_OUT        (1u << 1)

// UART GENI registers (Linux qcom_geni_serial.c).
#define GENI_SER_S_CLK_CFG       0x4c
#define SE_GENI_S_CMD0           0x630
#define SE_GENI_S_IRQ_STATUS     0x640
#define SE_GENI_S_IRQ_CLEAR      0x648
#define SE_GENI_TX_FIFO_STATUS   0x800
#define SE_UART_LOOPBACK_CFG     0x22c
#define SE_UART_TX_TRANS_CFG     0x25c
#define SE_UART_TX_WORD_LEN      0x268
#define SE_UART_TX_STOP_BIT_LEN  0x26c
#define SE_UART_TX_TRANS_LEN     0x270
#define SE_UART_RX_TRANS_CFG     0x280
#define SE_UART_RX_WORD_LEN      0x28c
#define SE_UART_RX_STALE_CNT     0x294
#define SE_UART_TX_PARITY_CFG    0x2a4
#define SE_UART_RX_PARITY_CFG    0x2a8
#define UART_CTS_MASK            (1u << 1)
#define UART_START_TX            1u
#define UART_START_READ          1u
#define GENI_SE_UART             2u
#define RX_LAST                  (1u << 31)
#define RX_LAST_BYTE_VALID_SHFT  28
#define QUP_SE_VERSION_2_5       0x20050000u

#define ELISH_BT_RX_MAX          24u

typedef struct {
  unsigned int  Result;        // 0 = all three commands sent; else failing step
  unsigned int  ClkOff;        // ElishClockOffMask after the vote (SPI branches)
  unsigned int  S6Cbcr;        // GCC wrap0 s6 CBCR after the RCG switch
  unsigned int  QupVersion;    // wrapper 0 HW version
  unsigned int  FwRevision;    // SE6 GENI_FW_REVISION_RO (proto 15:8, 2 = UART)
  unsigned int  ClkDiv;        // serial clock divider used for 115200
  unsigned int  SwCtrlBefore;  // gpio124 before BT_EN goes high
  unsigned int  SwCtrlAfter;   // gpio124 100 ms after
  unsigned int  BootBytes;     // bytes received right after power-up (discarded)
  unsigned int  RxCount[3];    // bytes received for each command
  unsigned char Rx[3][ELISH_BT_RX_MAX];
} ELISH_BT_PROBE;

static void
ElishS6ClockOn (unsigned long long Gcc, ELISH_BT_PROBE *Probe)
{
  unsigned long long Rcg = Gcc + ELISH_GCC_S6_RCG;
  unsigned int Wait;

  ELISH_WR32(Gcc + ELISH_GCC_VOTE, ELISH_RD32(Gcc + ELISH_GCC_VOTE) |
      ELISH_GCC_VOTE_BITS | ELISH_GCC_VOTE_S6);
  ELISH_WR32(Rcg + 4, ELISH_S6_RCG_CFG);
  ELISH_WR32(Rcg + 8, ELISH_S6_RCG_M);
  ELISH_WR32(Rcg + 0xc, ~(ELISH_S6_RCG_N - ELISH_S6_RCG_M) & 0xffffu);
  ELISH_WR32(Rcg + 0x10, ~ELISH_S6_RCG_N & 0xffffu);
  ELISH_WR32(Rcg, ELISH_RD32(Rcg) | 1u);
  for (Wait = 0; Wait < 1000 && (ELISH_RD32(Rcg) & 1u); Wait++) {
    ELISH_UDELAY(1);
  }
  for (Wait = 0; Wait < 1000; Wait++) {
    Probe->S6Cbcr = ELISH_RD32(Gcc + ELISH_GCC_S6_CBCR);
    if ((Probe->S6Cbcr & ELISH_CBCR_CLK_OFF) == 0) {
      break;
    }
    ELISH_UDELAY(1);
  }
  Probe->ClkOff = ElishClockOffMask(Gcc);
}

static void
ElishBtPinsInit (unsigned long long North)
{
  // ctl: pull[1:0] (0 none, 1 down, 3 up), function[5:2], 2 mA = drive 0.
  ELISH_WR32(ELISH_TLMM_CTL(North, 16), (1u << 2) | 0u);   // CTS, no pull
  ELISH_WR32(ELISH_TLMM_CTL(North, 17), (1u << 2) | 1u);   // RTS, pull-down
  ELISH_WR32(ELISH_TLMM_CTL(North, 18), (1u << 2) | 3u);   // TX, pull-up
  ELISH_WR32(ELISH_TLMM_CTL(North, 19), (1u << 2) | 0u);   // RX, no pull
  // BT_EN: GPIO output, driven low first (Android's bt_en_sleep state).
  ELISH_WR32(ELISH_TLMM_IO(North, ELISH_GPIO_BT_EN), 0);
  ELISH_WR32(ELISH_TLMM_CTL(North, ELISH_GPIO_BT_EN), ELISH_TLMM_OE | 1u);
}

static int
ElishUartInit (unsigned long long Se, ELISH_BT_PROBE *Probe)
{
  unsigned int Sampling, Depth;

  Probe->FwRevision = ELISH_RD32(Se + GENI_FW_REVISION_RO);
  if (((Probe->FwRevision >> 8) & 0xff) != GENI_SE_UART) {
    return 1;
  }
  Probe->QupVersion = ELISH_RD32(ELISH_QUP0_WRAPPER_BASE + 4);
  Sampling = Probe->QupVersion >= QUP_SE_VERSION_2_5 ? 16 : 32;
  Probe->ClkDiv = ELISH_S6_HZ / (115200u * Sampling);
  Depth = (ELISH_RD32(Se + SE_HW_PARAM_0) >> 16) & 0x3f;
  if (Depth < 4) {
    Depth = 16;
  }

  // geni_se_init(UART_RX_WM = 2, depth - 2) + FIFO mode, polled.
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
  ELISH_WR32(Se + SE_GENI_RX_WATERMARK_REG, 2);
  ELISH_WR32(Se + SE_GENI_RX_RFR_WATERMARK_REG, Depth - 2);

  // 8 bits, 4 per FIFO word, LSB first (geni_se_config_packing(8, 4, false)).
  ELISH_WR32(Se + SE_GENI_TX_PACKING_CFG0, 0x4380eu);
  ELISH_WR32(Se + SE_GENI_TX_PACKING_CFG1, 0xc3e0eu);
  ELISH_WR32(Se + SE_GENI_RX_PACKING_CFG0, 0x4380eu);
  ELISH_WR32(Se + SE_GENI_RX_PACKING_CFG1, 0xc3e0eu);
  ELISH_WR32(Se + SE_GENI_BYTE_GRAN, 0);

  // 115200 8N1, no parity.  CTS is ignored for this probe (UART_CTS_MASK) so
  // a missing handshake cannot stall TX; RX keeps driving RFR.
  ELISH_WR32(Se + SE_UART_LOOPBACK_CFG, 0);
  ELISH_WR32(Se + SE_UART_TX_TRANS_CFG, UART_CTS_MASK);
  ELISH_WR32(Se + SE_UART_TX_PARITY_CFG, 0);
  ELISH_WR32(Se + SE_UART_RX_TRANS_CFG, 0);
  ELISH_WR32(Se + SE_UART_RX_PARITY_CFG, 0);
  ELISH_WR32(Se + SE_UART_TX_WORD_LEN, 8);
  ELISH_WR32(Se + SE_UART_RX_WORD_LEN, 8);
  ELISH_WR32(Se + SE_UART_TX_STOP_BIT_LEN, 0);
  ELISH_WR32(Se + SE_UART_RX_STALE_CNT, 10u * 16u);
  ELISH_WR32(Se + SE_GENI_CLK_SEL, 0);
  ELISH_WR32(Se + GENI_SER_M_CLK_CFG, (Probe->ClkDiv << 4) | 1u);
  ELISH_WR32(Se + GENI_SER_S_CLK_CFG, (Probe->ClkDiv << 4) | 1u);

  // Secondary sequencer: receive continuously.
  ELISH_WR32(Se + SE_GENI_S_CMD0, UART_START_READ << 27);
  return 0;
}

// Collect whatever arrives within TimeoutUs (stops 20 ms after the last byte).
static unsigned int
ElishUartRead (unsigned long long Se, unsigned char *Buf, unsigned int Max,
    unsigned int TimeoutUs)
{
  unsigned int Got = 0, Idle = 0, Elapsed, Status, Words, Bytes, Word, Index;

  for (Elapsed = 0; Elapsed < TimeoutUs; Elapsed += 10) {
    Status = ELISH_RD32(Se + SE_GENI_RX_FIFO_STATUS);
    Words = Status & RX_FIFO_WC_MSK;
    if (Words == 0) {
      if (Got != 0 && ++Idle > 2000) {
        break;
      }
      ELISH_UDELAY(10);
      continue;
    }
    Idle = 0;
    while (Words-- > 0) {
      Word = ELISH_RD32(Se + SE_GENI_RX_FIFOn);
      Bytes = 4;
      if (Words == 0 && (Status & RX_LAST)) {
        Bytes = (Status >> RX_LAST_BYTE_VALID_SHFT) & 7u;
        if (Bytes == 0 || Bytes > 4) {
          Bytes = 4;
        }
      }
      for (Index = 0; Index < Bytes; Index++) {
        if (Got < Max) {
          Buf[Got] = (unsigned char)(Word >> (8 * Index));
        }
        Got++;
      }
    }
  }
  return Got;
}

static int
ElishUartWrite (unsigned long long Se, const unsigned char *Data, unsigned int Length)
{
  unsigned int Index, Count, Word, Wait;

  ELISH_WR32(Se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
  ELISH_WR32(Se + SE_UART_TX_TRANS_LEN, Length);
  ELISH_WR32(Se + SE_GENI_M_CMD0, UART_START_TX << 27);
  for (Index = 0; Index < Length; Index += 4) {
    Word = 0;
    for (Count = 0; Count < 4 && Index + Count < Length; Count++) {
      Word |= (unsigned int)Data[Index + Count] << (8 * Count);
    }
    ELISH_WR32(Se + SE_GENI_TX_FIFOn, Word);
  }
  for (Wait = 0; Wait < 100000; Wait++) {
    if (ELISH_RD32(Se + SE_GENI_M_IRQ_STATUS) & M_CMD_DONE_EN) {
      ELISH_WR32(Se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
      return 0;
    }
    ELISH_UDELAY(1);
  }
  return 1;
}

static void
ElishBtProbe (unsigned long long Gcc, unsigned long long North, ELISH_BT_PROBE *Probe)
{
  // H4: 0x01 = command.  HCI_Reset, HCI_Read_Local_Version_Information, and
  // the QCA vendor EDL_PATCH_GETVER (0xFC00, sub-command 0x19, as btqca.c).
  static const unsigned char Cmds[3][5] = {
    { 0x01, 0x03, 0x0c, 0x00, 0x00 },
    { 0x01, 0x01, 0x10, 0x00, 0x00 },
    { 0x01, 0x00, 0xfc, 0x01, 0x19 },
  };
  static const unsigned int Lens[3] = { 4, 4, 5 };
  unsigned char Boot[64];
  unsigned int Index;

  for (Index = 0; Index < sizeof(*Probe); Index++) {
    ((unsigned char *)Probe)[Index] = 0;
  }
  ElishS6ClockOn(Gcc, Probe);
  if ((Probe->S6Cbcr & ELISH_CBCR_CLK_OFF) != 0) {
    Probe->Result = 1;
    return;
  }
  ElishBtPinsInit(North);
  if (ElishUartInit(ELISH_SE6_BASE, Probe) != 0) {
    Probe->Result = 2;
    return;
  }

  // Power-up: BT_EN low 50 ms, high, then 100 ms for the ROM to come up.
  Probe->SwCtrlBefore = ELISH_RD32(ELISH_TLMM_IO(North, ELISH_GPIO_BT_SW_CTRL)) & 1u;
  ELISH_UDELAY(50000);
  ELISH_WR32(ELISH_TLMM_IO(North, ELISH_GPIO_BT_EN), ELISH_TLMM_IO_OUT);
  ELISH_UDELAY(100000);
  Probe->SwCtrlAfter = ELISH_RD32(ELISH_TLMM_IO(North, ELISH_GPIO_BT_SW_CTRL)) & 1u;
  Probe->BootBytes = ElishUartRead(ELISH_SE6_BASE, Boot, sizeof(Boot), 50000);

  for (Index = 0; Index < 3; Index++) {
    if (ElishUartWrite(ELISH_SE6_BASE, Cmds[Index], Lens[Index]) != 0) {
      Probe->Result = 3 + Index;
      return;
    }
    Probe->RxCount[Index] = ElishUartRead(ELISH_SE6_BASE, Probe->Rx[Index],
        ELISH_BT_RX_MAX, 300000);
  }
  Probe->Result = 0;
}

#endif
