/*++
    elishbt.sys - Bluetooth HCI transport for the QCA6390 on the Xiaomi Pad 5
    Pro (elish, SM8250) under Windows.

    There is no SM8250 UART/GPIO/clock driver stack here, so like the touch
    driver this one drives the hardware directly:

      - GCC: vote the QUPv3 wrapper 0 clocks and SE6 (0x52008 bits 6-9, 14,
        16), program the SE6 RCG for 7.3728 MHz;
      - TLMM (NORTH tile): gpio16-19 = qup6 CTS/RTS/TX/RX, gpio21 = BT_EN;
      - QUPv3 wrapper 0 serial engine 6 (0x998000) as a 115200 8N1 UART in
        FIFO mode, polled (Linux qcom_geni_serial.c);
      - QCA6390 firmware download as Linux btqca.c does it: EDL GETVER, the
        rampatch (htbtfw20.tlv) and NVM (htnv20.bin) as TLV segments of 243
        bytes with vendor command 0xFC00/0x1E, then HCI_Reset.  The NVM's HCI
        tag is patched to keep 115200 baud and in-band sleep off, and its
        deep-sleep tag is cleared (this transport has no IBS);
      - then it reports a child PDO with hardware ID MS_BTHX_BTHMINI, which the
        inbox bth.inf binds to BthMini, and serves the BTHX IOCTLs on it
        (Windows bthxddi.h): H4 packets in and out of the UART.

    The ACPI device (elish DSDT BTH0, _HID ELSH0B10) has no resources.
--*/

#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>
#include <bthxddi.h>

#define ELISH_TAG 'tBlE'

// ---- hardware (physical) -------------------------------------------------
#define GCC_PA            0x00100000ULL
#define GCC_SIZE          0x1F0000
#define SE6_PA            0x00998000ULL
#define SE6_SIZE          0x4000
#define QUP0_PA           0x009C0000ULL
#define QUP0_SIZE         0x1000
#define NORTH_PA          0x0F900000ULL
#define NORTH_SIZE        0x80000

#define GCC_VOTE          0x52008
#define GCC_VOTE_BITS     ((1u << 6) | (1u << 7) | (1u << 8) | (1u << 9) | (1u << 14) | (1u << 16))
#define GCC_S6_CBCR       0x1772c
#define GCC_S6_RCG        0x17730
#define S6_RCG_CFG        ((6u << 8) | (2u << 12) | 1u)   // GPLL0_EVEN, dual edge
#define S6_RCG_M          384u
#define S6_RCG_N          15625u
#define S6_HZ             7372800u
#define CBCR_CLK_OFF      (1u << 31)

#define TLMM_CTL(g)       (0x1000u * (g))
#define TLMM_IO(g)        (0x1000u * (g) + 4)
#define TLMM_OE           (1u << 9)
#define GPIO_BT_EN        21u

#define GENI_FORCE_DEFAULT_REG      0x20
#define GENI_OUTPUT_CTRL            0x24
#define GENI_CGC_CTRL               0x28
#define GENI_SER_M_CLK_CFG          0x48
#define GENI_SER_S_CLK_CFG          0x4c
#define GENI_FW_REVISION_RO         0x68
#define SE_GENI_CLK_SEL             0x7c
#define SE_UART_LOOPBACK_CFG        0x22c
#define SE_UART_TX_TRANS_CFG        0x25c
#define SE_UART_TX_WORD_LEN         0x268
#define SE_UART_TX_STOP_BIT_LEN     0x26c
#define SE_UART_TX_TRANS_LEN        0x270
#define SE_UART_RX_TRANS_CFG        0x280
#define SE_UART_RX_WORD_LEN         0x28c
#define SE_UART_RX_STALE_CNT        0x294
#define SE_UART_TX_PARITY_CFG       0x2a4
#define SE_UART_RX_PARITY_CFG       0x2a8
#define SE_GENI_BYTE_GRAN           0x254
#define SE_GENI_DMA_MODE_EN         0x258
#define SE_GENI_TX_PACKING_CFG0     0x260
#define SE_GENI_TX_PACKING_CFG1     0x264
#define SE_GENI_RX_PACKING_CFG0     0x284
#define SE_GENI_RX_PACKING_CFG1     0x288
#define SE_GENI_M_CMD0              0x600
#define SE_GENI_M_IRQ_STATUS        0x610
#define SE_GENI_M_IRQ_CLEAR         0x618
#define SE_GENI_S_CMD0              0x630
#define SE_GENI_S_IRQ_CLEAR         0x648
#define SE_GENI_TX_FIFOn            0x700
#define SE_GENI_RX_FIFOn            0x780
#define SE_GENI_TX_FIFO_STATUS      0x800
#define SE_GENI_RX_FIFO_STATUS      0x804
#define SE_GENI_RX_WATERMARK_REG    0x810
#define SE_GENI_RX_RFR_WATERMARK_REG 0x814
#define SE_DMA_TX_IRQ_CLR           0xc44
#define SE_DMA_RX_IRQ_CLR           0xd44
#define SE_GSI_EVENT_EN             0xe18
#define SE_IRQ_EN                   0xe1c
#define SE_HW_PARAM_0               0xe24
#define SE_DMA_GENERAL_CFG          0xe30
#define M_CMD_DONE_EN               (1u << 0)
#define RX_FIFO_WC_MSK              0x1ffffffu
#define RX_LAST                     (1u << 31)
#define UART_CTS_MASK               (1u << 1)

// ---- QCA / HCI -------------------------------------------------------------
#define H4_CMD       0x01
#define H4_ACL       0x02
#define H4_SCO       0x03
#define H4_EVT       0x04
#define EDL_OPCODE   0xFC00
#define EDL_GETVER   0x19
#define EDL_TLV_REQ  0x1E
#define TLV_SEG_MAX  243
#define HCI_EV_CC    0x0E
#define HCI_EV_VENDOR 0xFF
#define IBS_WAKE_IND  0xFD     // hci_qca in-band sleep protocol
#define IBS_WAKE_ACK  0xFC
#define IBS_SLEEP_IND 0xFE

#define PKT_MAX      (4 + 1024 + 16)   // H4 type + ACL header + payload
#define RXQ_SLOTS    64

typedef struct _ELISH_PKT {
    ULONG Len;              // bytes in Data (H4 type byte excluded)
    UCHAR Type;             // H4 type
    UCHAR Data[PKT_MAX];
} ELISH_PKT;

typedef struct _ELISH_BT {
    PUCHAR      Gcc, Se, Qup, North;
    WDFDEVICE   Fdo;
    WDFDEVICE   Pdo;
    WDFQUEUE    ReadQueue;        // pended IOCTL_BTHX_READ_HCI for events (PDO)
    WDFQUEUE    AclQueue;         // v9: pended IOCTL_BTHX_READ_HCI for ACL data
    ULONG       RdEvt, RdAcl, RdOther;   // v9: reads posted, by type
    ULONG       RdLast;   // v10: in->Type<<24 | out->Type<<16 | InLen<<8 | OutLen, 0x8000 same buf
    WDFSPINLOCK Lock;
    KEVENT      Stop;
    PKTHREAD    Thread;
    BOOLEAN     Ready;            // firmware loaded, PDO reported
    ULONG       TxDepth;
    // RX assembly (thread only)
    UCHAR       Rx[PKT_MAX + 1];
    ULONG       RxHave;
    // completed packets not yet handed to BthMini
    ELISH_PKT   Q[RXQ_SLOTS];
    ULONG       QHead, QTail;
    // diagnostics, also written to the device's registry key
    ULONG       Stage, FwStatus, RomVer, Segments, Dropped;
    // v3: BthMini traffic, written every ~2 s (ElishBtIo* values)
    ULONG       IoCalls, IoLastCode, IoLastSt, IoFails;
    ULONG       HciWrites, HciLastOp, HciReads, HciRxPkts;
    ULONG       IoMask, CapOutLen;    // v5: function bits seen, caps buffer size
    // v6: in-band sleep state and the last 4 non-packet bytes received
    BOOLEAN     PeerAsleep, WakeAcked;
    ULONG       IbsLast, IbsWakes;
    // v7: first 8 bytes (type, then data) of the last 4 packets queued
    ULONG       PkLog[8];
    // v8: time line, (ms since the PDO's first IOCTL << 16) | what
    ULONG       TLogv[16], TLogN;
    LONGLONG    T0;
    KMUTEX      TxMutex;
} ELISH_BT, *PELISH_BT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(ELISH_BT, ElishGet)

typedef struct _ELISH_PDO_CTX { PELISH_BT Bt; } ELISH_PDO_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(ELISH_PDO_CTX, ElishPdoGet)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD ElishDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE ElishPrepare;
EVT_WDF_DEVICE_RELEASE_HARDWARE ElishRelease;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL ElishPdoIoctl;
EVT_WDF_CHILD_LIST_CREATE_DEVICE ElishCreatePdo;

static ULONG Rd(PUCHAR b, ULONG o) { return READ_REGISTER_ULONG((volatile ULONG *)(b + o)); }
static VOID Wr(PUCHAR b, ULONG o, ULONG v) { WRITE_REGISTER_ULONG((volatile ULONG *)(b + o), v); }
static VOID Us(ULONG us) { KeStallExecutionProcessor(us); }
static VOID Ms(ULONG ms) { LARGE_INTEGER t; t.QuadPart = -10000LL * ms; KeDelayExecutionThread(KernelMode, FALSE, &t); }

static PUCHAR Map(ULONGLONG pa, SIZE_T size)
{
    PHYSICAL_ADDRESS p; p.QuadPart = (LONGLONG)pa;
    return (PUCHAR)MmMapIoSpaceEx(p, size, PAGE_READWRITE | PAGE_NOCACHE);
}

static VOID Status(PELISH_BT Bt, PCWSTR Name, ULONG Value)
{
    WDFKEY key; UNICODE_STRING n;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(Bt->Fdo, PLUGPLAY_REGKEY_DEVICE, KEY_WRITE,
            WDF_NO_OBJECT_ATTRIBUTES, &key))) return;
    RtlInitUnicodeString(&n, Name);
    WdfRegistryAssignULong(key, &n, Value);
    WdfRegistryClose(key);
}

// ---------------------------------------------------------------- hardware
static NTSTATUS HwInit(PELISH_BT Bt)
{
    ULONG wait, sampling, div, depth, ver;
    PUCHAR rcg = Bt->Gcc + GCC_S6_RCG, se = Bt->Se;

    // SE6 clock: vote, 7.3728 MHz M/N, wait for the branch.
    Wr(Bt->Gcc, GCC_VOTE, Rd(Bt->Gcc, GCC_VOTE) | GCC_VOTE_BITS);
    Wr(rcg, 4, S6_RCG_CFG);
    Wr(rcg, 8, S6_RCG_M);
    Wr(rcg, 0xc, ~(S6_RCG_N - S6_RCG_M) & 0xffffu);
    Wr(rcg, 0x10, ~S6_RCG_N & 0xffffu);
    Wr(rcg, 0, Rd(rcg, 0) | 1u);
    for (wait = 0; wait < 1000 && (Rd(rcg, 0) & 1u); wait++) Us(1);
    for (wait = 0; wait < 1000 && (Rd(Bt->Gcc, GCC_S6_CBCR) & CBCR_CLK_OFF); wait++) Us(1);
    if (Rd(Bt->Gcc, GCC_S6_CBCR) & CBCR_CLK_OFF) return STATUS_DEVICE_NOT_READY;

    // Pins: qup6 function 1; CTS no pull, RTS pull-down, TX pull-up, RX no pull.
    Wr(Bt->North, TLMM_CTL(16), (1u << 2) | 0u);
    Wr(Bt->North, TLMM_CTL(17), (1u << 2) | 1u);
    Wr(Bt->North, TLMM_CTL(18), (1u << 2) | 3u);
    Wr(Bt->North, TLMM_CTL(19), (1u << 2) | 0u);
    Wr(Bt->North, TLMM_IO(GPIO_BT_EN), 0);
    Wr(Bt->North, TLMM_CTL(GPIO_BT_EN), TLMM_OE | 1u);

    if (((Rd(se, GENI_FW_REVISION_RO) >> 8) & 0xff) != 2) return STATUS_DEVICE_CONFIGURATION_ERROR;
    ver = Rd(Bt->Qup, 4);
    sampling = ver >= 0x20050000u ? 16 : 32;
    div = S6_HZ / (115200u * sampling);
    depth = (Rd(se, SE_HW_PARAM_0) >> 16) & 0x3f;
    if (depth < 4) depth = 16;
    Bt->TxDepth = depth;

    Wr(se, SE_GSI_EVENT_EN, 0);
    Wr(se, 0x618 /*M_IRQ_CLEAR*/, 0xffffffffu);
    Wr(se, SE_GENI_S_IRQ_CLEAR, 0xffffffffu);
    Wr(se, SE_DMA_TX_IRQ_CLR, 0xffffffffu);
    Wr(se, SE_DMA_RX_IRQ_CLR, 0xffffffffu);
    Wr(se, SE_IRQ_EN, 0);
    Wr(se, GENI_CGC_CTRL, Rd(se, GENI_CGC_CTRL) | 0x7fu);
    Wr(se, SE_DMA_GENERAL_CFG, Rd(se, SE_DMA_GENERAL_CFG) | 0xfu);
    Wr(se, GENI_OUTPUT_CTRL, 0x7fu);
    Wr(se, GENI_FORCE_DEFAULT_REG, 1u);
    Wr(se, SE_GENI_DMA_MODE_EN, Rd(se, SE_GENI_DMA_MODE_EN) & ~1u);
    Wr(se, SE_GENI_RX_WATERMARK_REG, 2);
    Wr(se, SE_GENI_RX_RFR_WATERMARK_REG, depth - 2);
    Wr(se, SE_GENI_TX_PACKING_CFG0, 0x4380eu);
    Wr(se, SE_GENI_TX_PACKING_CFG1, 0xc3e0eu);
    Wr(se, SE_GENI_RX_PACKING_CFG0, 0x4380eu);
    Wr(se, SE_GENI_RX_PACKING_CFG1, 0xc3e0eu);
    Wr(se, SE_GENI_BYTE_GRAN, 0);
    Wr(se, SE_UART_LOOPBACK_CFG, 0);
    Wr(se, SE_UART_TX_TRANS_CFG, UART_CTS_MASK);
    Wr(se, SE_UART_TX_PARITY_CFG, 0);
    Wr(se, SE_UART_RX_TRANS_CFG, 0);
    Wr(se, SE_UART_RX_PARITY_CFG, 0);
    Wr(se, SE_UART_TX_WORD_LEN, 8);
    Wr(se, SE_UART_RX_WORD_LEN, 8);
    Wr(se, SE_UART_TX_STOP_BIT_LEN, 0);
    Wr(se, SE_UART_RX_STALE_CNT, 10u * 16u);
    Wr(se, SE_GENI_CLK_SEL, 0);
    Wr(se, GENI_SER_M_CLK_CFG, (div << 4) | 1u);
    Wr(se, GENI_SER_S_CLK_CFG, (div << 4) | 1u);
    Wr(se, SE_GENI_S_CMD0, 1u << 27);   // UART_START_READ, continuous
    return STATUS_SUCCESS;
}

// Send raw bytes; TX FIFO is filled only as space frees up.
static NTSTATUS UartWrite(PELISH_BT Bt, const UCHAR *Data, ULONG Len)
{
    PUCHAR se = Bt->Se;
    ULONG i = 0, n, w, wait;

    Wr(se, SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
    Wr(se, SE_UART_TX_TRANS_LEN, Len);
    Wr(se, SE_GENI_M_CMD0, 1u << 27);   // UART_START_TX
    while (i < Len) {
        for (wait = 0; (Rd(se, SE_GENI_TX_FIFO_STATUS) & 0x0fffffffu) >= Bt->TxDepth - 1; wait++) {
            if (wait > 200000) return STATUS_IO_TIMEOUT;
            Us(5);
        }
        w = 0;
        for (n = 0; n < 4 && i < Len; n++, i++) w |= (ULONG)Data[i] << (8 * n);
        Wr(se, SE_GENI_TX_FIFOn, w);
    }
    for (wait = 0; wait < 400000; wait++) {
        if (Rd(se, SE_GENI_M_IRQ_STATUS) & M_CMD_DONE_EN) {
            Wr(se, SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
            return STATUS_SUCCESS;
        }
        Us(5);
    }
    return STATUS_IO_TIMEOUT;
}

// Drain the RX FIFO into the H4 assembler; returns TRUE when a whole packet
// became available in Bt->Rx (RxHave bytes, type byte first).
static ULONG H4Need(const UCHAR *p, ULONG have)
{
    switch (p[0]) {
    case H4_EVT: return have < 3 ? 3 : 3 + p[2];
    case H4_ACL: return have < 5 ? 5 : 5 + (p[3] | (p[4] << 8));
    case H4_SCO: return have < 4 ? 4 : 4 + p[3];
    default:     return 0;
    }
}

static VOID QueuePacket(PELISH_BT Bt, const UCHAR *p, ULONG len);

// v8: what = HCI opcode written, 0xA0xx wake (xx ms), 0xE0xx event code xx
// queued, 0xB0xx READ_HCI completed.  First 16 entries only.
static VOID TLog(PELISH_BT Bt, ULONG What)
{
    LARGE_INTEGER now = KeQueryPerformanceCounter(NULL), f;
    KeQueryPerformanceCounter(&f);
    if (Bt->T0 == 0) Bt->T0 = now.QuadPart;
    if (Bt->TLogN < 16)
        Bt->TLogv[Bt->TLogN++] = (ULONG)(((now.QuadPart - Bt->T0) * 1000 / f.QuadPart) << 16) | (What & 0xffff);
}

static VOID RxPoll(PELISH_BT Bt, BOOLEAN Deliver, ELISH_PKT *Out, BOOLEAN *Got)
{
    PUCHAR se = Bt->Se;
    ULONG status, words, word, bytes, k, need;

    status = Rd(se, SE_GENI_RX_FIFO_STATUS);
    words = status & RX_FIFO_WC_MSK;
    while (words--) {
        word = Rd(se, SE_GENI_RX_FIFOn);
        bytes = 4;
        if (words == 0 && (status & RX_LAST)) {
            bytes = (status >> 28) & 7u;
            if (bytes == 0 || bytes > 4) bytes = 4;
        }
        for (k = 0; k < bytes; k++) {
            UCHAR c = (UCHAR)(word >> (8 * k));
            if (Bt->RxHave == 0 && c != H4_EVT && c != H4_ACL && c != H4_SCO) {
                // v6: QCA in-band sleep bytes between packets.
                if (c == IBS_WAKE_IND) {
                    static const UCHAR ack = IBS_WAKE_ACK;
                    Bt->PeerAsleep = FALSE;
                    (VOID)UartWrite(Bt, &ack, 1);
                } else if (c == IBS_SLEEP_IND) {
                    Bt->PeerAsleep = TRUE;
                } else if (c == IBS_WAKE_ACK) {
                    Bt->PeerAsleep = FALSE;
                    Bt->WakeAcked = TRUE;
                } else {
                    Bt->Dropped++;      // resync on a type byte
                }
                Bt->IbsLast = (Bt->IbsLast << 8) | c;
                continue;
            }
            Bt->Rx[Bt->RxHave++] = c;
            need = H4Need(Bt->Rx, Bt->RxHave);
            if (need > PKT_MAX) { Bt->RxHave = 0; Bt->Dropped++; continue; }
            if (Bt->RxHave >= need && need >= 3) {
                if (Deliver) {
                    QueuePacket(Bt, Bt->Rx, Bt->RxHave);
                } else if (Out != NULL && !*Got) {
                    Out->Type = Bt->Rx[0];
                    Out->Len = Bt->RxHave - 1;
                    RtlCopyMemory(Out->Data, Bt->Rx + 1, Out->Len);
                    *Got = TRUE;
                }
                Bt->RxHave = 0;
            }
        }
    }
}

// Firmware-download phase: wait for an event (code Want, or any when 0).
static NTSTATUS WaitEvent(PELISH_BT Bt, UCHAR Want, ELISH_PKT *Pkt, ULONG TimeoutMs)
{
    ULONG t;
    for (t = 0; t < TimeoutMs * 10; t++) {
        BOOLEAN got = FALSE;
        RxPoll(Bt, FALSE, Pkt, &got);
        if (got && Pkt->Type == H4_EVT && (Want == 0 || Pkt->Data[0] == Want)) return STATUS_SUCCESS;
        if (!got) Us(100);
    }
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS SendCmd(PELISH_BT Bt, USHORT Opcode, const UCHAR *Param, UCHAR Len)
{
    UCHAR buf[4 + 255];
    buf[0] = H4_CMD; buf[1] = (UCHAR)Opcode; buf[2] = (UCHAR)(Opcode >> 8); buf[3] = Len;
    if (Len) RtlCopyMemory(buf + 4, Param, Len);
    return UartWrite(Bt, buf, 4u + Len);
}

// Firmware sits next to the driver in the driver store; the INF stores that
// directory (%13%, a Win32 path) as ElishBtFwDir in the driver key.
static NTSTATUS LoadFile(PELISH_BT Bt, PCWSTR File, PUCHAR *Data, ULONG *Size)
{
    DECLARE_CONST_UNICODE_STRING(valueName, L"ElishBtFwDir");
    WCHAR pathBuf[300];
    UNICODE_STRING name, dir; OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io; HANDLE h;
    FILE_STANDARD_INFORMATION fsi; NTSTATUS st;
    WCHAR dirBuf[260];
    WDFKEY key;
    USHORT dirLen = 0;

    *Data = NULL; *Size = 0;
    st = WdfDeviceOpenRegistryKey(Bt->Fdo, PLUGPLAY_REGKEY_DRIVER, KEY_READ,
        WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (!NT_SUCCESS(st)) return st;
    RtlInitEmptyUnicodeString(&dir, dirBuf, sizeof(dirBuf));
    st = WdfRegistryQueryUnicodeString(key, &valueName, &dirLen, &dir);
    WdfRegistryClose(key);
    if (!NT_SUCCESS(st)) return st;
    RtlInitEmptyUnicodeString(&name, pathBuf, sizeof(pathBuf));
    RtlAppendUnicodeToString(&name, L"\\DosDevices\\");
    RtlAppendUnicodeStringToString(&name, &dir);
    RtlAppendUnicodeToString(&name, L"\\");
    st = RtlAppendUnicodeToString(&name, File);
    if (!NT_SUCCESS(st)) return st;
    InitializeObjectAttributes(&oa, &name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    st = ZwCreateFile(&h, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(st)) return st;
    st = ZwQueryInformationFile(h, &io, &fsi, sizeof(fsi), FileStandardInformation);
    if (NT_SUCCESS(st) && (fsi.EndOfFile.QuadPart == 0 || fsi.EndOfFile.QuadPart > 4 * 1024 * 1024))
        st = STATUS_INVALID_IMAGE_FORMAT;
    if (NT_SUCCESS(st)) {
        *Size = (ULONG)fsi.EndOfFile.QuadPart;
        *Data = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, *Size, ELISH_TAG);
        if (*Data == NULL) st = STATUS_INSUFFICIENT_RESOURCES;
        else st = ZwReadFile(h, NULL, NULL, NULL, &io, *Data, *Size, NULL, NULL);
    }
    ZwClose(h);
    if (!NT_SUCCESS(st) && *Data) { ExFreePoolWithTag(*Data, ELISH_TAG); *Data = NULL; }
    return st;
}

// NVM: keep 115200 baud, no in-band sleep, no deep sleep (no IBS here).
static VOID PatchNvm(PUCHAR d, ULONG size)
{
    ULONG idx = 4;
    while (idx + 12 <= size) {
        USHORT tag = (USHORT)(d[idx] | (d[idx + 1] << 8));
        USHORT len = (USHORT)(d[idx + 2] | (d[idx + 3] << 8));
        PUCHAR data = d + idx + 12;
        if (idx + 12 + len > size) break;
        // v3: was tag 2 (that is EDL_TAG_ID_BD_ADDR), so the controller kept
        // the NVM's own baud and IBS and never answered HCI_Reset.
        if (tag == 17 && len >= 3) {        // EDL_TAG_ID_HCI
            data[0] &= (UCHAR)~0x80;        // software in-band sleep off
            data[1] = 0;                    // QCA_BAUDRATE_115200 (>= WCN3991 layout)
        } else if (tag == 27 && len >= 1) { // EDL_TAG_ID_DEEP_SLEEP
            data[0] &= (UCHAR)~0x01;
        }
        idx += 12 + len;
    }
}

static NTSTATUS DownloadTlv(PELISH_BT Bt, PCWSTR File, BOOLEAN Nvm)
{
    PUCHAR d; ULONG size, off = 0, seg; NTSTATUS st;
    UCHAR cmd[2 + TLV_SEG_MAX], mode = 0;
    ELISH_PKT *ev;

    st = LoadFile(Bt, File, &d, &size);
    if (!NT_SUCCESS(st)) return st;
    ev = (ELISH_PKT *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*ev), ELISH_TAG);
    if (ev == NULL) { ExFreePoolWithTag(d, ELISH_TAG); return STATUS_INSUFFICIENT_RESOURCES; }
    if (Nvm) PatchNvm(d, size);
    else if (size > 14) mode = d[14];      // tlv_type_patch.download_mode
    while (off < size) {
        seg = min(TLV_SEG_MAX, size - off);
        cmd[0] = EDL_TLV_REQ; cmd[1] = (UCHAR)seg;
        RtlCopyMemory(cmd + 2, d + off, seg);
        st = SendCmd(Bt, EDL_OPCODE, cmd, (UCHAR)(seg + 2));
        if (!NT_SUCCESS(st)) break;
        off += seg;
        Bt->Segments++;
        // QCA_SKIP_EVT_VSE(1)/VSE_CC(3) skip the vendor event except on the
        // last segment, which is always acknowledged.
        // Linux waits for the vendor event; a command complete is taken as
        // an acknowledgement too, then any second event is drained.
        if (off >= size || seg < TLV_SEG_MAX || (mode != 1 && mode != 3)) {
            st = WaitEvent(Bt, 0, ev, 2000);
            if (!NT_SUCCESS(st)) break;
            if (ev->Data[0] != HCI_EV_VENDOR && ev->Data[0] != HCI_EV_CC) { st = STATUS_DEVICE_PROTOCOL_ERROR; break; }
            (VOID)WaitEvent(Bt, 0, ev, 3);
        }
    }
    // Leftover command-complete events from the downloads.
    while (NT_SUCCESS(WaitEvent(Bt, 0, ev, 50))) {}
    ExFreePoolWithTag(ev, ELISH_TAG);
    ExFreePoolWithTag(d, ELISH_TAG);
    return st;
}

static NTSTATUS FirmwareLoad(PELISH_BT Bt)
{
    static const UCHAR getver[1] = { EDL_GETVER };
    ELISH_PKT *ev;
    NTSTATUS st;

    ev = (ELISH_PKT *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*ev), ELISH_TAG);
    if (ev == NULL) return STATUS_INSUFFICIENT_RESOURCES;

    // BT_EN low 50 ms, high, 100 ms for the ROM; drop its boot byte(s).
    Wr(Bt->North, TLMM_IO(GPIO_BT_EN), 0);
    Ms(50);
    Wr(Bt->North, TLMM_IO(GPIO_BT_EN), 2u);
    Ms(150);
    while (NT_SUCCESS(WaitEvent(Bt, 0, ev, 20))) {}
    Bt->RxHave = 0;

    Bt->Stage = 1;
    st = SendCmd(Bt, EDL_OPCODE, getver, 1);
    if (NT_SUCCESS(st)) st = WaitEvent(Bt, 0, ev, 1000);
    if (NT_SUCCESS(st) && ev->Len >= 20) {
        // CC: 0E len 01 00 FC status 19 product(4) patch(2) rom(2) soc(4)
        Bt->RomVer = ev->Data[15] | (ev->Data[16] << 8);
    }
    if (!NT_SUCCESS(st)) goto out;

    Bt->Stage = 2;
    st = DownloadTlv(Bt, L"htbtfw20.tlv", FALSE);
    if (!NT_SUCCESS(st)) goto out;
    Bt->Stage = 3;
    st = DownloadTlv(Bt, L"htnv20.bin", TRUE);
    if (!NT_SUCCESS(st)) goto out;

    // v2: the controller restarts with the patch after the NVM; give it time
    // and resync the assembler.  v1 timed out here (stage 4, 0xC00000B5)
    // after all 800 segments went through.  A missing reply is not fatal:
    // BthMini sends its own HCI_Reset.
    Bt->Stage = 4;
    Ms(200);
    Bt->RxHave = 0;
    while (NT_SUCCESS(WaitEvent(Bt, 0, ev, 20))) {}
    st = SendCmd(Bt, 0x0C03, NULL, 0);      // HCI_Reset
    if (NT_SUCCESS(st)) st = WaitEvent(Bt, 0, ev, 5000);
    Bt->Stage = NT_SUCCESS(st) ? 5 : 6;     // 6 = reset unanswered, going on
    st = STATUS_SUCCESS;
out:
    ExFreePoolWithTag(ev, ELISH_TAG);
    return st;
}

// ---------------------------------------------------------------- RX path
static VOID ServeReads(PELISH_BT Bt)
{
    WDFREQUEST req;
    if (Bt->ReadQueue == NULL) return;
    for (;;) {
        ELISH_PKT *p;
        PBTHX_HCI_READ_WRITE_CONTEXT ctx;
        size_t outLen;
        NTSTATUS st;

        WdfSpinLockAcquire(Bt->Lock);
        if (Bt->QHead == Bt->QTail) { WdfSpinLockRelease(Bt->Lock); return; }
        p = &Bt->Q[Bt->QHead % RXQ_SLOTS];
        WdfSpinLockRelease(Bt->Lock);
        // v9: an event only completes a read posted for events, ACL data
        // only one posted for ACL (v8 handed an event to an ACL read and
        // BthPort timed out waiting for the command complete).
        if (!NT_SUCCESS(WdfIoQueueRetrieveNextRequest(
                p->Type == H4_ACL ? Bt->AclQueue : Bt->ReadQueue, &req))) return;

        st = WdfRequestRetrieveOutputBuffer(req, FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + p->Len,
            (PVOID *)&ctx, &outLen);
        if (NT_SUCCESS(st)) {
            ctx->DataLen = p->Len;
            ctx->Type = (p->Type == H4_EVT) ? (UCHAR)HciPacketEvent :
                        (p->Type == H4_ACL) ? (UCHAR)HciPacketAclData : (UCHAR)p->Type;
            RtlCopyMemory(ctx->Data, p->Data, p->Len);
            WdfSpinLockAcquire(Bt->Lock);
            Bt->QHead++;
            WdfSpinLockRelease(Bt->Lock);
            Bt->HciReads++;
            TLog(Bt, 0xB000 | (p->Data[0] & 0xff));
            WdfRequestCompleteWithInformation(req, STATUS_SUCCESS,
                FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + p->Len);
        } else {
            Bt->IoFails++;
            Bt->IoLastSt = (ULONG)st;
            WdfRequestComplete(req, st);
        }
    }
}

static VOID QueuePacket(PELISH_BT Bt, const UCHAR *p, ULONG len)
{
    WdfSpinLockAcquire(Bt->Lock);
    if (Bt->QTail - Bt->QHead < RXQ_SLOTS) {
        ELISH_PKT *q = &Bt->Q[Bt->QTail % RXQ_SLOTS];
        q->Type = p[0];
        q->Len = len - 1;
        RtlCopyMemory(q->Data, p + 1, len - 1);
        Bt->QTail++;
        {
            UCHAR b[8] = { 0 };
            ULONG slot = (Bt->HciRxPkts % 4) * 2;
            RtlCopyMemory(b, p, min(len, 8u));
            Bt->PkLog[slot] = (ULONG)b[0] << 24 | (ULONG)b[1] << 16 | (ULONG)b[2] << 8 | b[3];
            Bt->PkLog[slot + 1] = (ULONG)b[4] << 24 | (ULONG)b[5] << 16 | (ULONG)b[6] << 8 | b[7];
            if (Bt->T0 != 0) TLog(Bt, 0xE000 | b[1]);
        }
        Bt->HciRxPkts++;
    } else {
        Bt->Dropped++;
    }
    WdfSpinLockRelease(Bt->Lock);
}

static VOID ElishThread(PVOID Context)
{
    PELISH_BT Bt = (PELISH_BT)Context;
    LARGE_INTEGER period;
    NTSTATUS st;
    WDF_CHILD_IDENTIFICATION_DESCRIPTION_HEADER id;

    ExSetTimerResolution(10000, TRUE);     // 1 ms polling
    st = FirmwareLoad(Bt);
    Bt->FwStatus = (ULONG)st;
    Status(Bt, L"ElishBtStage", Bt->Stage);
    Status(Bt, L"ElishBtFwStatus", (ULONG)st);
    Status(Bt, L"ElishBtRomVer", Bt->RomVer);
    Status(Bt, L"ElishBtSegments", Bt->Segments);
    if (NT_SUCCESS(st)) {
        Bt->Ready = TRUE;
        WDF_CHILD_IDENTIFICATION_DESCRIPTION_HEADER_INIT(&id, sizeof(id));
        WdfChildListAddOrUpdateChildDescriptionAsPresent(WdfFdoGetDefaultChildList(Bt->Fdo), &id, NULL);
    }

    period.QuadPart = -10000;   // 1 ms
    while (KeWaitForSingleObject(&Bt->Stop, Executive, KernelMode, FALSE, &period) == STATUS_TIMEOUT) {
        static ULONG tick, lastSum = MAXULONG;
        if (!Bt->Ready) continue;
        if (++tick % 2000 == 0) {
            ULONG sum = Bt->IoCalls + Bt->HciWrites + Bt->HciReads + Bt->HciRxPkts + Bt->IoFails +
                        Bt->Dropped + Bt->IbsLast + Bt->IbsWakes + Bt->TLogN +
                        Bt->RdEvt + Bt->RdAcl + Bt->RdOther;
            if (sum != lastSum) {
                lastSum = sum;
                Status(Bt, L"ElishBtIoCalls", Bt->IoCalls);
                Status(Bt, L"ElishBtIoLastCode", Bt->IoLastCode);
                Status(Bt, L"ElishBtIoLastSt", Bt->IoLastSt);
                Status(Bt, L"ElishBtIoFails", Bt->IoFails);
                Status(Bt, L"ElishBtHciWrites", Bt->HciWrites);
                Status(Bt, L"ElishBtHciLastOp", Bt->HciLastOp);
                Status(Bt, L"ElishBtHciReads", Bt->HciReads);
                Status(Bt, L"ElishBtHciRxPkts", Bt->HciRxPkts);
                Status(Bt, L"ElishBtDropped", Bt->Dropped);
                Status(Bt, L"ElishBtIoMask", Bt->IoMask);
                Status(Bt, L"ElishBtCapOutLen", Bt->CapOutLen);
                Status(Bt, L"ElishBtIbsLast", Bt->IbsLast);
                Status(Bt, L"ElishBtIbsWakes", Bt->IbsWakes);
                Status(Bt, L"ElishBtRdTypes", Bt->RdEvt << 16 | (Bt->RdAcl & 0xff) << 8 | (Bt->RdOther & 0xff));
                Status(Bt, L"ElishBtRdLast", Bt->RdLast);
                {
                    static const PCWSTR names[8] = {
                        L"ElishBtPk0a", L"ElishBtPk0b", L"ElishBtPk1a", L"ElishBtPk1b",
                        L"ElishBtPk2a", L"ElishBtPk2b", L"ElishBtPk3a", L"ElishBtPk3b" };
                    ULONG i;
                    for (i = 0; i < 8; i++) Status(Bt, names[i], Bt->PkLog[i]);
                }
                {
                    WCHAR name[16] = L"ElishBtT00";
                    ULONG i;
                    for (i = 0; i < Bt->TLogN; i++) {
                        name[8] = (WCHAR)(L'0' + i / 10);
                        name[9] = (WCHAR)(L'0' + i % 10);
                        Status(Bt, name, Bt->TLogv[i]);
                    }
                }
            }
        }
        KeWaitForSingleObject(&Bt->TxMutex, Executive, KernelMode, FALSE, NULL);
        RxPoll(Bt, TRUE, NULL, NULL);
        KeReleaseMutex(&Bt->TxMutex, FALSE);
        ServeReads(Bt);
    }
    ExSetTimerResolution(0, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

// ---------------------------------------------------------------- PDO
VOID ElishPdoIoctl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutLen, size_t InLen, ULONG Code)
{
    PELISH_BT Bt = ElishPdoGet(WdfIoQueueGetDevice(Queue))->Bt;
    NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR info = 0;
    PVOID buf;
    UNREFERENCED_PARAMETER(InLen); UNREFERENCED_PARAMETER(OutLen);

    Bt->IoCalls++;
    Bt->IoLastCode = Code;
    Bt->IoMask |= 1u << (((Code >> 2) & 0xfff) & 31);
    if (Code == IOCTL_BTHX_QUERY_CAPABILITIES) Bt->CapOutLen = (ULONG)OutLen;
    switch (Code) {
    case IOCTL_BTHX_GET_VERSION:
        st = WdfRequestRetrieveOutputBuffer(Request, sizeof(BTHX_VERSION), &buf, NULL);
        if (NT_SUCCESS(st)) { ((PBTHX_VERSION)buf)->Version = BTHX_DDI_VERSION_1; info = sizeof(BTHX_VERSION); }
        break;
    case IOCTL_BTHX_SET_VERSION:
        st = STATUS_SUCCESS;
        break;
    case IOCTL_BTHX_QUERY_CAPABILITIES:
        st = WdfRequestRetrieveOutputBuffer(Request, sizeof(BTHX_CAPABILITIES), &buf, NULL);
        if (NT_SUCCESS(st)) {
            PBTHX_CAPABILITIES c = (PBTHX_CAPABILITIES)buf;
            RtlZeroMemory(c, sizeof(*c));
            // v5: as the SerialHCIBus sample.  With ScoSupportNone/0 BthMini
            // asked for the capabilities and then gave up (code 10, no HCI).
            c->MaxAclTransferInSize = 1024 + 4;
            c->ScoSupport = ScoSupportHCIBypass;
            c->MaxScoChannels = 1;
            c->IsDeviceIdleCapable = FALSE;
            c->IsDeviceWakeCapable = FALSE;
            info = sizeof(*c);
        }
        break;
    case IOCTL_BTHX_WRITE_HCI: {
        PBTHX_HCI_READ_WRITE_CONTEXT ctx; size_t len;
        st = WdfRequestRetrieveInputBuffer(Request, FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data), (PVOID *)&ctx, &len);
        if (NT_SUCCESS(st) && FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data) + (size_t)ctx->DataLen <= len &&
            ctx->DataLen <= PKT_MAX - 1) {
            UCHAR *tmp = (UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, ctx->DataLen + 1, ELISH_TAG);
            if (tmp == NULL) { st = STATUS_INSUFFICIENT_RESOURCES; break; }
            tmp[0] = (ctx->Type == HciPacketCommand) ? H4_CMD : (ctx->Type == HciPacketAclData) ? H4_ACL : ctx->Type;
            RtlCopyMemory(tmp + 1, ctx->Data, ctx->DataLen);
            Bt->HciWrites++;
            if (tmp[0] == H4_CMD && ctx->DataLen >= 2) Bt->HciLastOp = tmp[1] | (tmp[2] << 8);
            KeWaitForSingleObject(&Bt->TxMutex, Executive, KernelMode, FALSE, NULL);
            // v8: wake it before every packet, not only after a SLEEP_IND we
            // happened to see; v7 still had two BthPort command timeouts.
            {
                // v6: wake the controller first (WAKE_IND, wait up to 100 ms
                // for WAKE_ACK); events seen meanwhile go to the queue.
                static const UCHAR wake = IBS_WAKE_IND;
                ULONG t;
                Bt->WakeAcked = FALSE;
                Bt->IbsWakes++;
                (VOID)UartWrite(Bt, &wake, 1);
                for (t = 0; t < 1000 && !Bt->WakeAcked; t++) {
                    RxPoll(Bt, TRUE, NULL, NULL);
                    if (!Bt->WakeAcked) Us(100);
                }
                Bt->PeerAsleep = FALSE;
                TLog(Bt, 0xA000 | (t / 10));         // wake: ms waited
            }
            TLog(Bt, Bt->HciLastOp);
            st = UartWrite(Bt, tmp, ctx->DataLen + 1);
            KeReleaseMutex(&Bt->TxMutex, FALSE);
            ExFreePoolWithTag(tmp, ELISH_TAG);
            info = len;
        } else if (NT_SUCCESS(st)) {
            st = STATUS_INVALID_PARAMETER;
        }
        break;
    }
    case IOCTL_BTHX_READ_HCI: {
        // v9: the caller says in ctx->Type which kind of packet it wants.
        // v10: v9 found no type in the output buffer (6 reads, all "other");
        // take it from the input buffer when there is one.
        // v11: v10 showed InLen = 4, OutLen = 0x409: the input is a 4-byte
        // BTHX_HCI_PACKET_TYPE naming the kind of packet this read wants.
        PBTHX_HCI_READ_WRITE_CONTEXT ctx;
        PULONG in = NULL;
        ULONG type;
        st = WdfRequestRetrieveOutputBuffer(Request, FIELD_OFFSET(BTHX_HCI_READ_WRITE_CONTEXT, Data),
            (PVOID *)&ctx, NULL);
        if (!NT_SUCCESS(st)) break;
        if (!NT_SUCCESS(WdfRequestRetrieveInputBuffer(Request, sizeof(ULONG), (PVOID *)&in, NULL))) in = NULL;
        type = (in != NULL) ? *in : ctx->Type;
        Bt->RdLast = (type & 0xff) << 24 | (ULONG)InLen << 16 | (ULONG)(OutLen & 0xffff);
        if (type == HciPacketAclData) Bt->RdAcl++;
        else if (type == HciPacketEvent) Bt->RdEvt++;
        else Bt->RdOther++;
        st = WdfRequestForwardToIoQueue(Request,
            type == HciPacketAclData ? Bt->AclQueue : Bt->ReadQueue);
        if (NT_SUCCESS(st)) { ServeReads(Bt); return; }
        break;
    }
    default:
        break;
    }
    if (!NT_SUCCESS(st)) { Bt->IoFails++; Bt->IoLastSt = (ULONG)st; }
    WdfRequestCompleteWithInformation(Request, st, info);
}

NTSTATUS ElishCreatePdo(WDFCHILDLIST List, PWDF_CHILD_IDENTIFICATION_DESCRIPTION_HEADER Id, PWDFDEVICE_INIT Init)
{
    DECLARE_CONST_UNICODE_STRING(devid, L"ELISHBT\\QCA6390");
    DECLARE_CONST_UNICODE_STRING(hwid, L"MS_BTHX_BTHMINI");   // inbox bth.inf -> BthMini
    DECLARE_CONST_UNICODE_STRING(instid, L"ELISH_QCA6390_BT");
    DECLARE_CONST_UNICODE_STRING(desc, L"Qualcomm QCA6390 Bluetooth (elish UART)");
    PELISH_BT Bt = ElishGet(WdfChildListGetDevice(List));
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_IO_QUEUE_CONFIG qc;
    WDFDEVICE pdo;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Id);

    WdfDeviceInitSetDeviceType(Init, FILE_DEVICE_BLUETOOTH);
    st = WdfPdoInitAssignDeviceID(Init, &devid);
    if (NT_SUCCESS(st)) st = WdfPdoInitAddHardwareID(Init, &hwid);
    if (NT_SUCCESS(st)) st = WdfPdoInitAssignInstanceID(Init, &instid);
    if (NT_SUCCESS(st)) st = WdfPdoInitAddDeviceText(Init, &desc, &desc, 0x409);
    if (!NT_SUCCESS(st)) return st;
    WdfPdoInitSetDefaultLocale(Init, 0x409);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, ELISH_PDO_CTX);
    st = WdfDeviceCreate(&Init, &attr, &pdo);
    if (!NT_SUCCESS(st)) return st;
    ElishPdoGet(pdo)->Bt = Bt;
    Bt->Pdo = pdo;

    // v4: not power managed.  BthMini sends IOCTL_BTHX_GET_VERSION before the
    // PDO is started; a power-managed queue held it until D0, which never
    // came (device "configured" but never started, 0 IOCTLs seen).
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc, WdfIoQueueDispatchParallel);
    qc.EvtIoDeviceControl = ElishPdoIoctl;
    qc.EvtIoInternalDeviceControl = ElishPdoIoctl;
    qc.PowerManaged = WdfFalse;
    st = WdfIoQueueCreate(pdo, &qc, WDF_NO_OBJECT_ATTRIBUTES, NULL);
    if (!NT_SUCCESS(st)) return st;
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchManual);
    qc.PowerManaged = WdfFalse;
    st = WdfIoQueueCreate(pdo, &qc, WDF_NO_OBJECT_ATTRIBUTES, &Bt->ReadQueue);
    if (!NT_SUCCESS(st)) return st;
    return WdfIoQueueCreate(pdo, &qc, WDF_NO_OBJECT_ATTRIBUTES, &Bt->AclQueue);
}

// ---------------------------------------------------------------- FDO
NTSTATUS ElishPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Trans)
{
    PELISH_BT Bt = ElishGet(Device);
    HANDLE h;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Raw); UNREFERENCED_PARAMETER(Trans);

    Bt->Gcc = Map(GCC_PA, GCC_SIZE);
    Bt->Se = Map(SE6_PA, SE6_SIZE);
    Bt->Qup = Map(QUP0_PA, QUP0_SIZE);
    Bt->North = Map(NORTH_PA, NORTH_SIZE);
    if (!Bt->Gcc || !Bt->Se || !Bt->Qup || !Bt->North) return STATUS_INSUFFICIENT_RESOURCES;
    st = HwInit(Bt);
    Status(Bt, L"ElishBtHwInit", (ULONG)st);
    if (!NT_SUCCESS(st)) return st;

    KeInitializeEvent(&Bt->Stop, NotificationEvent, FALSE);
    KeInitializeMutex(&Bt->TxMutex, 0);
    st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, ElishThread, Bt);
    if (!NT_SUCCESS(st)) return st;
    ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, NULL, KernelMode, (PVOID *)&Bt->Thread, NULL);
    ZwClose(h);
    return STATUS_SUCCESS;
}

NTSTATUS ElishRelease(WDFDEVICE Device, WDFCMRESLIST Trans)
{
    PELISH_BT Bt = ElishGet(Device);
    UNREFERENCED_PARAMETER(Trans);
    if (Bt->Thread) {
        KeSetEvent(&Bt->Stop, 0, FALSE);
        KeWaitForSingleObject(Bt->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(Bt->Thread);
        Bt->Thread = NULL;
    }
    if (Bt->North) Wr(Bt->North, TLMM_IO(GPIO_BT_EN), 0);   // radio off
    if (Bt->Gcc) MmUnmapIoSpace(Bt->Gcc, GCC_SIZE);
    if (Bt->Se) MmUnmapIoSpace(Bt->Se, SE6_SIZE);
    if (Bt->Qup) MmUnmapIoSpace(Bt->Qup, QUP0_SIZE);
    if (Bt->North) MmUnmapIoSpace(Bt->North, NORTH_SIZE);
    Bt->Gcc = Bt->Se = Bt->Qup = Bt->North = NULL;
    return STATUS_SUCCESS;
}

NTSTATUS ElishDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_CHILD_LIST_CONFIG cl;
    WDF_OBJECT_ATTRIBUTES attr;
    WDFDEVICE dev;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(Driver);

    WdfDeviceInitSetDeviceType(Init, FILE_DEVICE_BUS_EXTENDER);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = ElishPrepare;
    pnp.EvtDeviceReleaseHardware = ElishRelease;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &pnp);

    WDF_CHILD_LIST_CONFIG_INIT(&cl, sizeof(WDF_CHILD_IDENTIFICATION_DESCRIPTION_HEADER), ElishCreatePdo);
    WdfFdoInitSetDefaultChildListConfig(Init, &cl, WDF_NO_OBJECT_ATTRIBUTES);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, ELISH_BT);
    st = WdfDeviceCreate(&Init, &attr, &dev);
    if (!NT_SUCCESS(st)) return st;
    ElishGet(dev)->Fdo = dev;
    st = WdfSpinLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &ElishGet(dev)->Lock);
    return st;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, ElishDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
