/*
 * elishbl.sys - Xiaomi Pad 5 Pro (elish) display backlight for Windows.
 *
 * The panel backlight is a Kinetic KTZ8866 at I2C address 0x11 on QUPv3
 * wrapper 1 serial engine 3 (Linux "i2c11", 0xa8c000).  There is no SM8250
 * I2C controller driver on this port, so - like nt36xxx.sys and elishbt.sys -
 * this driver maps GCC and the serial engine itself and runs the GENI I2C
 * protocol polled, in FIFO mode.  The bootloader already set up the panel,
 * the pins and the KTZ8866 (it shows the splash screen), so only the two
 * brightness registers are written.
 *
 * Bound to ACPI\ELSH0B12 (DSDT node BKL0, no _CRS).  User mode opens
 * \\.\ElishBacklight:
 *   IOCTL_ELISHBL_SET  in:  ULONG level 0..2047
 *   IOCTL_ELISHBL_GET  out: ELISHBL_STATE
 * The last level is kept in the device's "Device Parameters\Brightness" and
 * applied again at start.
 *
 * Register values: Linux drivers/clk/qcom/gcc-sm8250.c (clocks),
 * drivers/i2c/busses/i2c-qcom-geni.c (GENI I2C), drivers/video/backlight/
 * ktz8866.c (brightness = 11 bits, LSB register 0x04 bits 2:0, MSB 0x05).
 */
#include <ntddk.h>
#include <wdf.h>
#include <wdmsec.h>

#define ELISH_GCC_BASE      0x00100000ULL
#define ELISH_GCC_SIZE      0x001F0000
#define ELISH_SE11_BASE     0x00A8C000ULL   /* QUPv3 wrap1 SE3 = i2c11 */
#define ELISH_SE_SIZE       0x4000

/* GCC: wrap1 core 2x/core, m/s AHB and S3 are all voted in 0x52008. */
#define GCC_VOTE            0x52008
#define GCC_VOTE_BITS       ((1u << 18) | (1u << 19) | (1u << 20) | (1u << 21) | (1u << 25))
#define GCC_S3_CMD_RCGR     0x183a0
#define GCC_S3_CFG_RCGR     0x183a4
#define CBCR_CLK_OFF        (1u << 31)
#define CBCR_HW_CTL         (1u << 1)

/* GENI serial engine */
#define GENI_FORCE_DEFAULT_REG   0x20
#define GENI_OUTPUT_CTRL         0x24
#define GENI_CGC_CTRL            0x28
#define SE_GENI_STATUS           0x40
#define GENI_SER_M_CLK_CFG       0x48
#define GENI_FW_REVISION_RO      0x68
#define SE_GENI_CLK_SEL          0x7c
#define SE_GENI_BYTE_GRAN        0x254
#define SE_GENI_DMA_MODE_EN      0x258
#define SE_GENI_TX_PACKING_CFG0  0x260
#define SE_GENI_TX_PACKING_CFG1  0x264
#define SE_I2C_TX_TRANS_LEN      0x26c
#define SE_I2C_RX_TRANS_LEN      0x270
#define SE_I2C_SCL_COUNTERS      0x278
#define SE_GENI_RX_PACKING_CFG0  0x284
#define SE_GENI_RX_PACKING_CFG1  0x288
#define SE_GENI_M_CMD0           0x600
#define SE_GENI_M_IRQ_STATUS     0x610
#define SE_GENI_M_IRQ_EN         0x614
#define SE_GENI_M_IRQ_CLEAR      0x618
#define SE_GENI_S_IRQ_CLEAR      0x648
#define SE_GENI_TX_FIFOn         0x700
#define SE_GENI_TX_WATERMARK_REG 0x80c
#define SE_DMA_TX_IRQ_CLR        0xc44
#define SE_DMA_RX_IRQ_CLR        0xd44
#define SE_GSI_EVENT_EN          0xe18
#define SE_IRQ_EN                0xe1c
#define SE_DMA_GENERAL_CFG       0xe30

#define GENI_SE_I2C              3
#define M_CMD_DONE_EN            (1u << 0)
#define M_ERROR_BITS             (0x3eu | (0x3fu << 9))   /* overrun..abort, GP_IRQ0-5 (NACK, bus errors) */
#define I2C_WRITE                0x1
#define SLV_ADDR_SHFT            9

#define KTZ8866_ADDR             0x11
#define KTZ_BL_BRT_LSB           0x04
#define KTZ_BL_BRT_MSB           0x05
#define ELISHBL_MAX              2047

#define FILE_DEVICE_ELISHBL      0x8B11
#define IOCTL_ELISHBL_SET  CTL_CODE(FILE_DEVICE_ELISHBL, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_ELISHBL_GET  CTL_CODE(FILE_DEVICE_ELISHBL, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* Diagnostic for the xHCI hang: run one fixed step, in ULONG step, out 8 ULONGs. */
#define IOCTL_ELISHBL_USBSTEP CTL_CODE(FILE_DEVICE_ELISHBL, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* DWC3 core in host mode (the UEFI's ExitBootServices setup) as an xHCI, with
 * no interrupt connected and no USB0 node in the DSDT. */
#define ELISH_USB_BASE      0x0A600000ULL
#define ELISH_USB_SIZE      0xD000
#define ELISH_SMMU_BASE     0x15000000ULL   /* apps_smmu, Linux sm8250.dtsi */
#define ELISH_SMMU_SIZE     0x2000
#define ELISH_HSPHY_BASE    0x088E3000ULL   /* usb_1_hsphy */
#define ELISH_HSPHY_SIZE    0x400
#define USB_SP_MAX          64          /* scratchpad pages */
#define USB_MEM_SIZE        (0x5000 + USB_SP_MAX * 0x1000)  /* DCBAA, rings, ERST, scratchpad */
#define USB_CMD_OFF         0x1000
#define USB_EVT_OFF         0x2000
#define USB_ERST_OFF        0x3000
#define USB_SPA_OFF         0x4000
#define USB_SP_OFF          0x5000
#define XHCI_USBCMD         0x00
#define XHCI_USBSTS         0x04
#define XHCI_CRCR           0x18
#define XHCI_DCBAAP         0x30
#define XHCI_CONFIG         0x38
#define XHCI_PORTSC1        0x400
#define XHCI_PORTSC2        0x410
#define XHCI_CMD_RUN        (1u << 0)
#define XHCI_CMD_HCRST      (1u << 1)
#define XHCI_STS_HCH        (1u << 0)
#define XHCI_STS_CNR        (1u << 11)
#define XHCI_TRB_NOOP_CMD   (23u << 10)

typedef struct _ELISHBL_STATE {
    ULONG Level;        /* last level written */
    ULONG LastStatus;   /* NTSTATUS of the last I2C write */
    ULONG FwRevision;   /* GENI_FW_REVISION_RO (protocol in bits 15:8, 3 = I2C) */
    ULONG LastIrq;      /* M_IRQ_STATUS of the last command */
} ELISHBL_STATE;

typedef struct _DEVICE_CONTEXT {
    volatile UCHAR *Gcc;
    volatile UCHAR *Se;
    WDFWAITLOCK     Lock;
    ELISHBL_STATE   State;
    volatile UCHAR *Usb;
    PUCHAR          UsbMem;
    PHYSICAL_ADDRESS UsbMemPa;
} DEVICE_CONTEXT, *PDEVICE_CONTEXT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, GetContext)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD ElishBlDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE ElishBlPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE ElishBlReleaseHardware;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL ElishBlIoctl;

static __forceinline ULONG Rd(volatile UCHAR *Base, ULONG Off) { return READ_REGISTER_ULONG((volatile ULONG *)(Base + Off)); }
static __forceinline VOID Wr(volatile UCHAR *Base, ULONG Off, ULONG V) { WRITE_REGISTER_ULONG((volatile ULONG *)(Base + Off), V); }

static NTSTATUS ElishBlClocksOn(PDEVICE_CONTEXT Ctx)
{
    static const ULONG Cbcr[] = { 0x18004, 0x18008, 0x23140, 0x23138, 0x1839c };
    ULONG Index, Wait, Off = 0;

    Wr(Ctx->Gcc, GCC_VOTE, Rd(Ctx->Gcc, GCC_VOTE) | GCC_VOTE_BITS);
    for (Wait = 0; Wait < 1000; Wait++) {
        Off = 0;
        for (Index = 0; Index < ARRAYSIZE(Cbcr); Index++) {
            ULONG V = Rd(Ctx->Gcc, Cbcr[Index]);
            if ((V & CBCR_HW_CTL) == 0 && (V & CBCR_CLK_OFF) != 0) Off |= 1u << Index;
        }
        if (Off == 0) break;
        KeStallExecutionProcessor(1);
    }
    if (Off != 0) return STATUS_DEVICE_NOT_READY;
    /* Serial clock from TCXO 19.2 MHz undivided (the I2C timing below assumes it). */
    if ((Rd(Ctx->Gcc, GCC_S3_CFG_RCGR) & 0x371f) != 0) {
        Wr(Ctx->Gcc, GCC_S3_CFG_RCGR, Rd(Ctx->Gcc, GCC_S3_CFG_RCGR) & ~0x371fu);
        Wr(Ctx->Gcc, GCC_S3_CMD_RCGR, Rd(Ctx->Gcc, GCC_S3_CMD_RCGR) | 1u);
        for (Wait = 0; Wait < 1000 && (Rd(Ctx->Gcc, GCC_S3_CMD_RCGR) & 1u); Wait++)
            KeStallExecutionProcessor(1);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS ElishBlGeniInit(PDEVICE_CONTEXT Ctx)
{
    volatile UCHAR *Se = Ctx->Se;

    Ctx->State.FwRevision = Rd(Se, GENI_FW_REVISION_RO);
    if (((Ctx->State.FwRevision >> 8) & 0xff) != GENI_SE_I2C)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    /* geni_se_init() in FIFO mode with the SE interrupt line off: polled. */
    Wr(Se, SE_GSI_EVENT_EN, 0);
    Wr(Se, SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
    Wr(Se, SE_GENI_S_IRQ_CLEAR, 0xffffffffu);
    Wr(Se, SE_DMA_TX_IRQ_CLR, 0xffffffffu);
    Wr(Se, SE_DMA_RX_IRQ_CLR, 0xffffffffu);
    Wr(Se, SE_IRQ_EN, 0);
    Wr(Se, GENI_CGC_CTRL, Rd(Se, GENI_CGC_CTRL) | 0x7fu);
    Wr(Se, SE_DMA_GENERAL_CFG, Rd(Se, SE_DMA_GENERAL_CFG) | 0xfu);
    Wr(Se, GENI_OUTPUT_CTRL, 0x7fu);
    Wr(Se, GENI_FORCE_DEFAULT_REG, 1u);
    Wr(Se, SE_GENI_DMA_MODE_EN, Rd(Se, SE_GENI_DMA_MODE_EN) & ~1u);
    Wr(Se, SE_GENI_M_IRQ_EN, Rd(Se, SE_GENI_M_IRQ_EN) | M_CMD_DONE_EN | M_ERROR_BITS);
    /* 8-bit words, four per FIFO entry, first byte in bits 7:0. */
    Wr(Se, SE_GENI_TX_PACKING_CFG0, 0x7f8feu);
    Wr(Se, SE_GENI_TX_PACKING_CFG1, 0xffefeu);
    Wr(Se, SE_GENI_RX_PACKING_CFG0, 0x7f8feu);
    Wr(Se, SE_GENI_RX_PACKING_CFG1, 0xffefeu);
    Wr(Se, SE_GENI_BYTE_GRAN, 0);
    /* 400 kHz from 19.2 MHz: clk_div 2, t_high 5, t_low 11, t_cycle 22. */
    Wr(Se, SE_GENI_CLK_SEL, 0);
    Wr(Se, GENI_SER_M_CLK_CFG, (2u << 4) | 1u);
    Wr(Se, SE_I2C_SCL_COUNTERS, (5u << 20) | (11u << 10) | 22u);
    return STATUS_SUCCESS;
}

/* One I2C write of 1..4 bytes to Addr, polled. */
static NTSTATUS ElishBlI2cWrite(PDEVICE_CONTEXT Ctx, UCHAR Addr, const UCHAR *Data, ULONG Len)
{
    volatile UCHAR *Se = Ctx->Se;
    ULONG Word = 0, Index, Wait, Irq = 0;

    for (Index = 0; Index < Len && Index < 4; Index++) Word |= (ULONG)Data[Index] << (8 * Index);
    Wr(Se, SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
    Wr(Se, SE_I2C_TX_TRANS_LEN, Len);
    Wr(Se, SE_GENI_M_CMD0, (I2C_WRITE << 27) | ((ULONG)Addr << SLV_ADDR_SHFT));
    Wr(Se, SE_GENI_TX_FIFOn, Word);
    for (Wait = 0; Wait < 20000; Wait++) {
        Irq = Rd(Se, SE_GENI_M_IRQ_STATUS);
        if (Irq & (M_CMD_DONE_EN | M_ERROR_BITS)) break;
        KeStallExecutionProcessor(1);
    }
    /* After an error the command is still running; wait for its done bit. */
    for (; Wait < 20000 && !(Rd(Se, SE_GENI_M_IRQ_STATUS) & M_CMD_DONE_EN); Wait++)
        KeStallExecutionProcessor(1);
    Ctx->State.LastIrq = Irq;
    Wr(Se, SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
    if (!(Irq & M_CMD_DONE_EN) && Wait >= 20000) return STATUS_IO_TIMEOUT;
    if (Irq & M_ERROR_BITS) return STATUS_DEVICE_PROTOCOL_ERROR;
    return STATUS_SUCCESS;
}

static NTSTATUS ElishBlSetLevel(PDEVICE_CONTEXT Ctx, ULONG Level)
{
    UCHAR Lsb[2], Msb[2];
    NTSTATUS Status;

    if (Level > ELISHBL_MAX) Level = ELISHBL_MAX;
    Lsb[0] = KTZ_BL_BRT_LSB; Lsb[1] = (UCHAR)(Level & 0x7);
    Msb[0] = KTZ_BL_BRT_MSB; Msb[1] = (UCHAR)((Level >> 3) & 0xff);
    WdfWaitLockAcquire(Ctx->Lock, NULL);
    Status = ElishBlI2cWrite(Ctx, KTZ8866_ADDR, Lsb, 2);
    if (NT_SUCCESS(Status)) Status = ElishBlI2cWrite(Ctx, KTZ8866_ADDR, Msb, 2);
    if (NT_SUCCESS(Status)) Ctx->State.Level = Level;
    Ctx->State.LastStatus = (ULONG)Status;
    WdfWaitLockRelease(Ctx->Lock);
    return Status;
}

#ifdef ELISH_USB_DIAG   /* xHCI hang diagnostic, off in the release driver */
static VOID UsbWr64(volatile UCHAR *Base, ULONG Off, ULONGLONG V)
{
    Wr(Base, Off, (ULONG)V);
    Wr(Base, Off + 4, (ULONG)(V >> 32));
}

/* Wait until (Reg & Mask) == Want; returns the microseconds taken, or ~0. */
static ULONG UsbWait(volatile UCHAR *Base, ULONG Off, ULONG Mask, ULONG Want, ULONG Us)
{
    ULONG Wait;
    for (Wait = 0; Wait < Us; Wait += 10) {
        if ((Rd(Base, Off) & Mask) == Want) return Wait;
        KeStallExecutionProcessor(10);
    }
    return 0xffffffffu;
}

static NTSTATUS ElishUsbStep(PDEVICE_CONTEXT Ctx, ULONG Step, ULONG *Out)
{
    volatile UCHAR *U = Ctx->Usb, *Op, *Rt, *Db;
    volatile ULONG *Event;
    PHYSICAL_ADDRESS Low, High, Skip, Pa;
    ULONG *Trb, Wait, Sp;
    ULONGLONG *Slot;

    if (U == NULL) {
        Pa.QuadPart = ELISH_USB_BASE;
        U = Ctx->Usb = (volatile UCHAR *)MmMapIoSpaceEx(Pa, ELISH_USB_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (U == NULL) return STATUS_INSUFFICIENT_RESOURCES;
    }
    Op = U + (Rd(U, 0x00) & 0xff);
    Rt = U + (Rd(U, 0x18) & ~0x1fu);
    Db = U + (Rd(U, 0x14) & ~0x3u);

    switch (Step) {
    case 0:     /* Read only: is the core still alive, and in host mode? */
        Out[0] = Rd(U, 0x00); Out[1] = Rd(U, 0x04); Out[2] = Rd(U, 0x10);
        Out[3] = Rd(U, 0x08); Out[4] = Rd(Op, XHCI_USBSTS);
        Out[5] = Rd(U, 0xc110); Out[6] = Rd(U, 0xc120); Out[7] = Rd(U, 0xc40c);
        return STATUS_SUCCESS;
    case 1:     /* Halt. */
        Wr(Op, XHCI_USBCMD, Rd(Op, XHCI_USBCMD) & ~XHCI_CMD_RUN);
        Out[0] = UsbWait(Op, XHCI_USBSTS, XHCI_STS_HCH, XHCI_STS_HCH, 20000);
        Out[1] = Rd(Op, XHCI_USBSTS);
        return STATUS_SUCCESS;
    case 2:     /* HCRST: what the inbox driver does first. */
        Wr(Op, XHCI_USBCMD, Rd(Op, XHCI_USBCMD) | XHCI_CMD_HCRST);
        KeStallExecutionProcessor(1000);
        Out[0] = UsbWait(Op, XHCI_USBCMD, XHCI_CMD_HCRST, 0, 500000);
        Out[1] = UsbWait(Op, XHCI_USBSTS, XHCI_STS_CNR, 0, 500000);
        Out[2] = Rd(Op, XHCI_USBCMD); Out[3] = Rd(Op, XHCI_USBSTS);
        Out[4] = Rd(U, 0xc110);
        return STATUS_SUCCESS;
    case 3:     /* Rings: DCBAA, a NOOP on the command ring, one event segment. */
        if (Ctx->UsbMem == NULL) {
            /* Below 4 GB: run at 0x2_7FF85000 reset the whole tablet. */
            Low.QuadPart = 0; High.QuadPart = 0xFFFFFFFFLL; Skip.QuadPart = 0;
            Ctx->UsbMem = (PUCHAR)MmAllocateContiguousNodeMemory(USB_MEM_SIZE, Low, High, Skip,
                PAGE_READWRITE | PAGE_NOCACHE, MM_ANY_NODE_OK);
            if (Ctx->UsbMem == NULL) return STATUS_INSUFFICIENT_RESOURCES;
            Ctx->UsbMemPa = MmGetPhysicalAddress(Ctx->UsbMem);
        }
        RtlZeroMemory(Ctx->UsbMem, USB_MEM_SIZE);
        Trb = (ULONG *)(Ctx->UsbMem + USB_CMD_OFF);
        Trb[3] = XHCI_TRB_NOOP_CMD | 1u;
        Trb = (ULONG *)(Ctx->UsbMem + USB_ERST_OFF);
        Trb[0] = (ULONG)(Ctx->UsbMemPa.QuadPart + USB_EVT_OFF);
        Trb[1] = (ULONG)((ULONGLONG)(Ctx->UsbMemPa.QuadPart + USB_EVT_OFF) >> 32);
        Trb[2] = 16;
        /* HCSPARAMS2 scratchpad count: the core uses these pages as soon as it
         * runs, so DCBAA[0] must point at them (xHCI 4.20). */
        Sp = ((Rd(U, 0x08) >> 27) & 0x1fu) | (((Rd(U, 0x08) >> 21) & 0x1fu) << 5);
        if (Sp > USB_SP_MAX) return STATUS_BUFFER_TOO_SMALL;
        Slot = (ULONGLONG *)(Ctx->UsbMem + USB_SPA_OFF);
        for (Wait = 0; Wait < Sp; Wait++)
            Slot[Wait] = (ULONGLONG)Ctx->UsbMemPa.QuadPart + USB_SP_OFF + Wait * 0x1000ull;
        if (Sp != 0) *(ULONGLONG *)Ctx->UsbMem = (ULONGLONG)Ctx->UsbMemPa.QuadPart + USB_SPA_OFF;
        KeMemoryBarrier();
        Wr(Op, XHCI_CONFIG, 1);
        UsbWr64(Op, XHCI_DCBAAP, (ULONGLONG)Ctx->UsbMemPa.QuadPart);
        UsbWr64(Op, XHCI_CRCR, (ULONGLONG)(Ctx->UsbMemPa.QuadPart + USB_CMD_OFF) | 1u);
        Wr(Rt, 0x28, 1);    /* interrupter 0 ERSTSZ */
        UsbWr64(Rt, 0x38, (ULONGLONG)(Ctx->UsbMemPa.QuadPart + USB_EVT_OFF));
        UsbWr64(Rt, 0x30, (ULONGLONG)(Ctx->UsbMemPa.QuadPart + USB_ERST_OFF));
        Out[0] = Ctx->UsbMemPa.LowPart; Out[1] = (ULONG)Ctx->UsbMemPa.HighPart;
        Out[2] = Rd(Op, XHCI_USBSTS); Out[3] = Sp;
        return STATUS_SUCCESS;
    case 4:     /* Run, interrupts off. */
        Wr(Op, XHCI_USBCMD, Rd(Op, XHCI_USBCMD) | XHCI_CMD_RUN);
        Out[0] = UsbWait(Op, XHCI_USBSTS, XHCI_STS_HCH, 0, 20000);
        Out[1] = Rd(Op, XHCI_USBCMD); Out[2] = Rd(Op, XHCI_USBSTS);
        return STATUS_SUCCESS;
    case 5:     /* Ports. */
        Out[0] = Rd(Op, XHCI_PORTSC1); Out[1] = Rd(Op, XHCI_PORTSC2);
        Out[2] = Rd(Op, XHCI_USBSTS);
        return STATUS_SUCCESS;
    case 6:     /* DMA: ring doorbell 0, the core reads the NOOP and writes an event. */
        if (Ctx->UsbMem == NULL) return STATUS_DEVICE_NOT_READY;
        Wr(Db, 0, 0);
        Event = (volatile ULONG *)(Ctx->UsbMem + USB_EVT_OFF);
        for (Wait = 0; Wait < 100000 && !(Event[3] & 1u); Wait += 10)
            KeStallExecutionProcessor(10);
        Out[0] = Wait < 100000 ? Wait : 0xffffffffu;
        Out[1] = Event[0]; Out[2] = Event[1]; Out[3] = Event[2]; Out[4] = Event[3];
        Out[5] = Rd(Op, XHCI_USBSTS); Out[6] = Rd(Op, XHCI_CRCR);
        return STATUS_SUCCESS;
    case 7:     /* Leave it idle. */
        Wr(Op, XHCI_USBCMD, Rd(Op, XHCI_USBCMD) & ~XHCI_CMD_RUN);
        Out[0] = UsbWait(Op, XHCI_USBSTS, XHCI_STS_HCH, XHCI_STS_HCH, 20000);
        Out[1] = Rd(Op, XHCI_USBSTS);
        return STATUS_SUCCESS;
    case 15:    /* The "xo" clock of usb_1 (GCC_USB3_SEC_CLKREF_EN), found off. */
        if (Ctx->Gcc == NULL) return STATUS_DEVICE_NOT_READY;
        Out[0] = Rd(Ctx->Gcc, 0x8c010);
        Wr(Ctx->Gcc, 0x8c010, Out[0] | 1u);
        Out[1] = UsbWait(Ctx->Gcc, 0x8c010, CBCR_CLK_OFF, 0, 1000);
        Out[2] = Rd(Ctx->Gcc, 0x8c010);
        return STATUS_SUCCESS;
    case 11:    /* GCC: master and mock UTMI root clocks (200 / 19.2 MHz in Linux), read only. */
        if (Ctx->Gcc == NULL) return STATUS_DEVICE_NOT_READY;
        Out[0] = Rd(Ctx->Gcc, 0xf020); Out[1] = Rd(Ctx->Gcc, 0xf024);
        Out[2] = Rd(Ctx->Gcc, 0xf038); Out[3] = Rd(Ctx->Gcc, 0xf03c);
        Out[4] = Rd(Ctx->Gcc, 0xf050); Out[5] = Rd(Ctx->Gcc, 0xf010);
        Out[6] = Rd(Ctx->Gcc, 0xf01c); Out[7] = Rd(Ctx->Gcc, 0xf05c);
        return STATUS_SUCCESS;
    case 12:    /* GCC: remaining branches, clock references, PHY reset, read only. */
        if (Ctx->Gcc == NULL) return STATUS_DEVICE_NOT_READY;
        Out[0] = Rd(Ctx->Gcc, 0xf018); Out[1] = Rd(Ctx->Gcc, 0xf054);
        Out[2] = Rd(Ctx->Gcc, 0xf058); Out[3] = Rd(Ctx->Gcc, 0xf07c);
        Out[4] = Rd(Ctx->Gcc, 0xf080); Out[5] = Rd(Ctx->Gcc, 0x8c010);
        Out[6] = Rd(Ctx->Gcc, 0x12000); Out[7] = Rd(Ctx->Gcc, 0xf000);
        return STATUS_SUCCESS;
    case 13:    /* DWC3 globals, read only. */
        Out[0] = Rd(U, 0xc100); Out[1] = Rd(U, 0xc110); Out[2] = Rd(U, 0xc118);
        Out[3] = Rd(U, 0xc12c); Out[4] = Rd(U, 0xc200); Out[5] = Rd(U, 0xc2c0);
        Out[6] = Rd(U, 0xc630); Out[7] = Rd(U, 0xc164);
        return STATUS_SUCCESS;
    case 14: {  /* SNPS femto USB2 PHY, read only. */
        volatile UCHAR *Phy;
        Pa.QuadPart = ELISH_HSPHY_BASE;
        Phy = (volatile UCHAR *)MmMapIoSpaceEx(Pa, ELISH_HSPHY_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (Phy == NULL) return STATUS_INSUFFICIENT_RESOURCES;
        Out[0] = Rd(Phy, 0x3c); Out[1] = Rd(Phy, 0x40); Out[2] = Rd(Phy, 0x50);
        Out[3] = Rd(Phy, 0x54); Out[4] = Rd(Phy, 0x58); Out[5] = Rd(Phy, 0x5c);
        Out[6] = Rd(Phy, 0x64); Out[7] = Rd(Phy, 0xa0);
        MmUnmapIoSpace((PVOID)Phy, ELISH_HSPHY_SIZE);
        return STATUS_SUCCESS;
    }
    case 8:     /* SMMU global registers, read only. */
    case 9: {   /* SMMU stream match for the USB stream (SID 0, Linux iommus = <&apps_smmu 0x0 0x0>). */
        volatile UCHAR *Smmu;
        ULONG Index, Count, Smr, Match = 0xffffffffu;
        Pa.QuadPart = ELISH_SMMU_BASE;
        Smmu = (volatile UCHAR *)MmMapIoSpaceEx(Pa, ELISH_SMMU_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (Smmu == NULL) return STATUS_INSUFFICIENT_RESOURCES;
        Count = Rd(Smmu, 0x20) & 0xff;      /* IDR0 NUMSMRG */
        if (Step == 8) {
            Out[0] = Rd(Smmu, 0x00); Out[1] = Rd(Smmu, 0x08); Out[2] = Rd(Smmu, 0x20);
            Out[3] = Rd(Smmu, 0x24); Out[4] = Rd(Smmu, 0x48); Out[5] = Rd(Smmu, 0x50);
            Out[6] = Rd(Smmu, 0x54);
        } else {
            for (Index = 0; Index < Count && Match == 0xffffffffu; Index++) {
                Smr = Rd(Smmu, 0x800 + Index * 4);
                /* VALID, and stream 0 inside ID/MASK. */
                if ((Smr & (1u << 31)) && (Smr & 0x7fffu & ~((Smr >> 16) & 0x7fffu)) == 0) Match = Index;
            }
            Out[0] = Count; Out[1] = Match;
            if (Match != 0xffffffffu) {
                Out[2] = Rd(Smmu, 0x800 + Match * 4);
                Out[3] = Rd(Smmu, 0xc00 + Match * 4);
            }
            Out[4] = Rd(Smmu, 0x800); Out[5] = Rd(Smmu, 0xc00);
        }
        MmUnmapIoSpace((PVOID)Smmu, ELISH_SMMU_SIZE);
        return STATUS_SUCCESS;
    }
    case 10: {  /* Let SID 0 through: a free stream match group, S2CR type bypass. */
        volatile UCHAR *Smmu;
        ULONG Index, Count, Free = 0xffffffffu;
        Pa.QuadPart = ELISH_SMMU_BASE;
        Smmu = (volatile UCHAR *)MmMapIoSpaceEx(Pa, ELISH_SMMU_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
        if (Smmu == NULL) return STATUS_INSUFFICIENT_RESOURCES;
        Count = Rd(Smmu, 0x20) & 0xff;
        for (Index = Count; Index > 0 && Free == 0xffffffffu; Index--)
            if (!(Rd(Smmu, 0x800 + (Index - 1) * 4) & (1u << 31))) Free = Index - 1;
        Out[0] = Free;
        if (Free != 0xffffffffu) {
            Wr(Smmu, 0xc00 + Free * 4, 1u << 16);
            Wr(Smmu, 0x800 + Free * 4, 1u << 31);
            KeMemoryBarrier();
            Out[1] = Rd(Smmu, 0x800 + Free * 4);
            Out[2] = Rd(Smmu, 0xc00 + Free * 4);
        }
        Out[3] = Rd(Smmu, 0x48);
        MmUnmapIoSpace((PVOID)Smmu, ELISH_SMMU_SIZE);
        return STATUS_SUCCESS;
    }
    default:
        if (Step >= 100 && Step < 100 + 128) {  /* One stream match group, read only. */
            volatile UCHAR *Smmu;
            Pa.QuadPart = ELISH_SMMU_BASE;
            Smmu = (volatile UCHAR *)MmMapIoSpaceEx(Pa, ELISH_SMMU_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
            if (Smmu == NULL) return STATUS_INSUFFICIENT_RESOURCES;
            Out[0] = Rd(Smmu, 0x800 + (Step - 100) * 4);
            Out[1] = Rd(Smmu, 0xc00 + (Step - 100) * 4);
            MmUnmapIoSpace((PVOID)Smmu, ELISH_SMMU_SIZE);
            return STATUS_SUCCESS;
        }
        return STATUS_INVALID_PARAMETER;
    }
}
#endif /* ELISH_USB_DIAG */

static VOID ElishBlSaveParam(WDFDEVICE Device, PCWSTR Name, ULONG Value)
{
    WDFKEY Key;
    UNICODE_STRING Str;
    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(Device, PLUGPLAY_REGKEY_DEVICE, KEY_WRITE,
            WDF_NO_OBJECT_ATTRIBUTES, &Key))) {
        RtlInitUnicodeString(&Str, Name);
        WdfRegistryAssignULong(Key, &Str, Value);
        WdfRegistryClose(Key);
    }
}

static BOOLEAN ElishBlLoadParam(WDFDEVICE Device, PCWSTR Name, ULONG *Value)
{
    WDFKEY Key;
    UNICODE_STRING Str;
    BOOLEAN Ok = FALSE;
    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(Device, PLUGPLAY_REGKEY_DEVICE, KEY_READ,
            WDF_NO_OBJECT_ATTRIBUTES, &Key))) {
        RtlInitUnicodeString(&Str, Name);
        Ok = NT_SUCCESS(WdfRegistryQueryULong(Key, &Str, Value));
        WdfRegistryClose(Key);
    }
    return Ok;
}

NTSTATUS ElishBlPrepareHardware(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
    PDEVICE_CONTEXT Ctx = GetContext(Device);
    PHYSICAL_ADDRESS Pa;
    NTSTATUS Status;
    ULONG Level;
    UNREFERENCED_PARAMETER(Raw);
    UNREFERENCED_PARAMETER(Translated);

    Pa.QuadPart = ELISH_GCC_BASE;
    Ctx->Gcc = (volatile UCHAR *)MmMapIoSpaceEx(Pa, ELISH_GCC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    Pa.QuadPart = ELISH_SE11_BASE;
    Ctx->Se = (volatile UCHAR *)MmMapIoSpaceEx(Pa, ELISH_SE_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (Ctx->Gcc == NULL || Ctx->Se == NULL) return STATUS_INSUFFICIENT_RESOURCES;

    Status = ElishBlClocksOn(Ctx);
    if (NT_SUCCESS(Status)) Status = ElishBlGeniInit(Ctx);
    ElishBlSaveParam(Device, L"ElishBlFwRevision", Ctx->State.FwRevision);
    ElishBlSaveParam(Device, L"ElishBlInitStatus", (ULONG)Status);
    /* A failure here leaves the device started, so GET still reports why. */
    if (NT_SUCCESS(Status) && ElishBlLoadParam(Device, L"Brightness", &Level)) {
        ElishBlSetLevel(Ctx, Level);
        ElishBlSaveParam(Device, L"ElishBlRestoreStatus", Ctx->State.LastStatus);
    }
    Ctx->State.LastStatus = (ULONG)Status;
    return STATUS_SUCCESS;
}

NTSTATUS ElishBlReleaseHardware(WDFDEVICE Device, WDFCMRESLIST Translated)
{
    PDEVICE_CONTEXT Ctx = GetContext(Device);
    UNREFERENCED_PARAMETER(Translated);
    if (Ctx->Se) { MmUnmapIoSpace((PVOID)Ctx->Se, ELISH_SE_SIZE); Ctx->Se = NULL; }
    if (Ctx->Gcc) { MmUnmapIoSpace((PVOID)Ctx->Gcc, ELISH_GCC_SIZE); Ctx->Gcc = NULL; }
#ifdef ELISH_USB_DIAG
    if (Ctx->Usb) { MmUnmapIoSpace((PVOID)Ctx->Usb, ELISH_USB_SIZE); Ctx->Usb = NULL; }
    if (Ctx->UsbMem) { MmFreeContiguousMemory(Ctx->UsbMem); Ctx->UsbMem = NULL; }
#endif
    return STATUS_SUCCESS;
}

VOID ElishBlIoctl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutLen, size_t InLen, ULONG Code)
{
    WDFDEVICE Device = WdfIoQueueGetDevice(Queue);
    PDEVICE_CONTEXT Ctx = GetContext(Device);
    NTSTATUS Status = STATUS_INVALID_DEVICE_REQUEST;
    size_t Info = 0;
    PVOID Buf = NULL;
    UNREFERENCED_PARAMETER(OutLen);
    UNREFERENCED_PARAMETER(InLen);

    if (Code == IOCTL_ELISHBL_SET) {
        Status = WdfRequestRetrieveInputBuffer(Request, sizeof(ULONG), &Buf, NULL);
        if (NT_SUCCESS(Status)) {
            if (Ctx->Se == NULL || Ctx->Gcc == NULL) Status = STATUS_DEVICE_NOT_READY;
            else Status = ElishBlSetLevel(Ctx, *(ULONG *)Buf);
            if (NT_SUCCESS(Status)) ElishBlSaveParam(Device, L"Brightness", Ctx->State.Level);
        }
    } else if (Code == IOCTL_ELISHBL_GET) {
        Status = WdfRequestRetrieveOutputBuffer(Request, sizeof(ELISHBL_STATE), &Buf, NULL);
        if (NT_SUCCESS(Status)) {
            *(ELISHBL_STATE *)Buf = Ctx->State;
            Info = sizeof(ELISHBL_STATE);
        }
#ifdef ELISH_USB_DIAG
    } else if (Code == IOCTL_ELISHBL_USBSTEP) {
        PVOID In;
        ULONG Step, Out[8];
        Status = WdfRequestRetrieveInputBuffer(Request, sizeof(ULONG), &In, NULL);
        if (NT_SUCCESS(Status)) Status = WdfRequestRetrieveOutputBuffer(Request, sizeof(Out), &Buf, NULL);
        if (NT_SUCCESS(Status)) {
            Step = *(ULONG *)In;
            RtlZeroMemory(Out, sizeof(Out));
            Status = ElishUsbStep(Ctx, Step, Out);
            RtlCopyMemory(Buf, Out, sizeof(Out));
            Info = sizeof(Out);
        }
#endif
    }
    WdfRequestCompleteWithInformation(Request, Status, Info);
}

NTSTATUS ElishBlDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS Pnp;
    WDF_OBJECT_ATTRIBUTES Attr;
    WDF_IO_QUEUE_CONFIG QueueCfg;
    WDFDEVICE Device;
    NTSTATUS Status;
    DECLARE_CONST_UNICODE_STRING(Name, L"\\Device\\ElishBacklight");
    DECLARE_CONST_UNICODE_STRING(Link, L"\\DosDevices\\ElishBacklight");
    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&Pnp);
    Pnp.EvtDevicePrepareHardware = ElishBlPrepareHardware;
    Pnp.EvtDeviceReleaseHardware = ElishBlReleaseHardware;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &Pnp);
    /* The brightness app runs unelevated: let everyone open the device.  An
     * SDDL string needs a named device object, else STATUS_INVALID_SECURITY_DESCR. */
    Status = WdfDeviceInitAssignName(Init, &Name);
    if (!NT_SUCCESS(Status)) return Status;
    Status = WdfDeviceInitAssignSDDLString(Init, &SDDL_DEVOBJ_SYS_ALL_ADM_RWX_WORLD_RW_RES_R);
    if (!NT_SUCCESS(Status)) return Status;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, DEVICE_CONTEXT);
    Status = WdfDeviceCreate(&Init, &Attr, &Device);
    if (!NT_SUCCESS(Status)) return Status;
    Status = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &GetContext(Device)->Lock);
    if (!NT_SUCCESS(Status)) return Status;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&QueueCfg, WdfIoQueueDispatchSequential);
    QueueCfg.EvtIoDeviceControl = ElishBlIoctl;
    QueueCfg.PowerManaged = WdfFalse;
    Status = WdfIoQueueCreate(Device, &QueueCfg, WDF_NO_OBJECT_ATTRIBUTES, NULL);
    if (!NT_SUCCESS(Status)) return Status;
    return WdfDeviceCreateSymbolicLink(Device, &Link);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG Config;
    WDF_DRIVER_CONFIG_INIT(&Config, ElishBlDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
}
