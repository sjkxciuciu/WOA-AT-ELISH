/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved.
    Copyright (c) Bingxing Wang. All Rights Reserved.
    Copyright (c) LumiaWoA authors. All Rights Reserved.

    Module Name:

        spb.c

    Abstract:

        elish: direct GENI SPI (QUPv3 SE4) access for the NT36523, replacing
        the SPB I/O target of the original driver.  Clock, pin and SE set-up
        come from ElishNt36Spi.h, shared with the UEFI probe that read the
        chip ID (v151).  Transfers here stream through the 16-word FIFOs so
        a single chip-select cycle can carry a whole 63 KB firmware block.

    Environment:

        Kernel mode

--*/

#include <internal.h>
#include <controller.h>
#include "spb.h"
#include <spb.tmh>

#define ELISH_RD32(Address)        READ_REGISTER_ULONG((volatile ULONG *)(ULONG_PTR)(Address))
#define ELISH_WR32(Address, Value) WRITE_REGISTER_ULONG((volatile ULONG *)(ULONG_PTR)(Address), (Value))
#define ELISH_UDELAY(Us)           KeStallExecutionProcessor(Us)
#include "ElishNt36Spi.h"

#define ELISH_GCC_SIZE    0x1F0000
#define ELISH_SE4_SIZE    0x4000
#define ELISH_NORTH_SIZE  0xC000
#define ELISH_SOUTH_SIZE  0x28000

#define SE_GENI_TX_FIFO_STATUS 0x800
#define TX_FIFO_WC_MSK         0xfffffffu
#define SPI_TX_ONLY            1u
#define ELISH_FIFO_WORDS       16u

static ULONG_PTR Va(PVOID Map) { return (ULONG_PTR)Map; }

//
// One chip-select cycle of Length bytes.  Rx == NULL sends only (SPI_TX_ONLY);
// otherwise it is full duplex and Rx gets every received byte.
//
static NTSTATUS
ElishTransfer(
    IN SPB_CONTEXT *Ctx,
    IN const UCHAR *Tx,
    OUT UCHAR *Rx,
    IN ULONG Length
)
{
    ULONG_PTR se = Va(Ctx->Se4Map);
    ULONG sent = 0, got = 0, idle = 0, word, count, k, irq;

    if (Length == 0 || Length > ELISH_XFER_MAX)
    {
        return STATUS_INVALID_PARAMETER;
    }

    (void)ElishGeniDrainRx(se);
    irq = ElishGeniCommand(se, SPI_CS_ASSERT, 0);
    if ((irq & M_CMD_DONE_EN) == 0)
    {
        return STATUS_IO_TIMEOUT;
    }

    ELISH_WR32(se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
    ELISH_WR32(se + SE_SPI_TX_TRANS_LEN, Length);
    ELISH_WR32(se + SE_SPI_RX_TRANS_LEN, Rx != NULL ? Length : 0);
    ELISH_WR32(se + SE_GENI_M_CMD0,
        ((Rx != NULL ? SPI_FULL_DUPLEX : SPI_TX_ONLY) << 27) | SPI_FRAGMENTATION);

    while (sent < Length || (Rx != NULL && got < Length))
    {
        BOOLEAN progress = FALSE;

        if (sent < Length)
        {
            count = ELISH_RD32(se + SE_GENI_TX_FIFO_STATUS) & TX_FIFO_WC_MSK;
            while (count < ELISH_FIFO_WORDS - 1 && sent < Length)
            {
                word = 0;
                for (k = 0; k < 4 && sent + k < Length; k++)
                {
                    word |= (ULONG)Tx[sent + k] << (8 * k);
                }
                ELISH_WR32(se + SE_GENI_TX_FIFOn, word);
                sent += k;
                count++;
                progress = TRUE;
            }
        }

        if (Rx != NULL)
        {
            count = ELISH_RD32(se + SE_GENI_RX_FIFO_STATUS) & RX_FIFO_WC_MSK;
            while (count-- > 0)
            {
                word = ELISH_RD32(se + SE_GENI_RX_FIFOn);
                for (k = 0; k < 4 && got < Length; k++)
                {
                    Rx[got++] = (UCHAR)(word >> (8 * k));
                }
                progress = TRUE;
            }
        }

        if (progress)
        {
            idle = 0;
        }
        else if (++idle > 200000)
        {
            break;
        }
        else
        {
            KeStallExecutionProcessor(1);
        }
    }

    for (idle = 0; idle < 200000; idle++)
    {
        irq = ELISH_RD32(se + SE_GENI_M_IRQ_STATUS);
        if (irq & M_CMD_DONE_EN)
        {
            break;
        }
        KeStallExecutionProcessor(1);
    }
    ELISH_WR32(se + SE_GENI_M_IRQ_CLEAR, 0xffffffffu);
    (void)ElishGeniDrainRx(se);
    ElishGeniCommand(se, SPI_CS_DEASSERT, 0);

    if (sent != Length || (Rx != NULL && got != Length) || (irq & M_CMD_DONE_EN) == 0)
    {
        Trace(TRACE_LEVEL_ERROR, TRACE_SPB,
            "elish spi: len=%u sent=%u got=%u irq=%08x", Length, sent, got, irq);
        return STATUS_IO_TIMEOUT;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
SpbWriteDataSynchronously(
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR Address,
    IN PVOID Data,
    IN ULONG Length
)
/*++
    One write cycle: Address (callers pass addr | 0x80) followed by Length
    payload bytes.
--*/
{
    NTSTATUS status;

    if (Length + 1 > ELISH_XFER_MAX)
    {
        return STATUS_INVALID_PARAMETER;
    }

    WdfWaitLockAcquire(SpbContext->SpbLock, NULL);
    SpbContext->TxBuffer[0] = Address;
    if (Length != 0)
    {
        RtlCopyMemory(SpbContext->TxBuffer + 1, Data, Length);
    }
    status = ElishTransfer(SpbContext, SpbContext->TxBuffer, NULL, Length + 1);
    WdfWaitLockRelease(SpbContext->SpbLock);
    return status;
}

NTSTATUS
SpbReadDataSynchronously(
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR Address,
    _In_reads_bytes_(Length) PVOID Data,
    IN ULONG Length,
    IN BOOLEAN hack
)
/*++
    One read cycle (CTP_SPI_READ): Address (addr & 0x7F), a dummy byte, then
    Length data bytes, which are returned.  hack is kept for the callers but
    no longer changes anything: every read skips the two leading bytes.
--*/
{
    NTSTATUS status;

    UNREFERENCED_PARAMETER(hack);

    if (Length + 2 > ELISH_XFER_MAX)
    {
        return STATUS_INVALID_PARAMETER;
    }

    WdfWaitLockAcquire(SpbContext->SpbLock, NULL);
    RtlZeroMemory(SpbContext->TxBuffer, Length + 2);
    SpbContext->TxBuffer[0] = Address & 0x7F;
    status = ElishTransfer(SpbContext, SpbContext->TxBuffer, SpbContext->RxBuffer, Length + 2);
    if (NT_SUCCESS(status))
    {
        RtlCopyMemory(Data, SpbContext->RxBuffer + 2, Length);
    }
    WdfWaitLockRelease(SpbContext->SpbLock);
    return status;
}

// TLMM per-GPIO tile (pinctrl-msm, sm8250): intr_cfg at +8, intr_status at +0xC.
#define ELISH_TLMM_INTR_CFG(Base, Gpio)    ((Base) + 0x1000ULL * (Gpio) + 8)
#define ELISH_TLMM_INTR_STATUS(Base, Gpio) ((Base) + 0x1000ULL * (Gpio) + 0xC)
// raw status latch (bit 4) + falling edge (detection 2 << 2, polarity bit 1);
// the enable bit (0) stays clear so nothing reaches the GIC.
#define ELISH_TLMM_LATCH_FALLING           0x1Au

VOID
SpbIrqConfigure(
    _In_ SPB_CONTEXT *SpbContext
)
{
    ULONG_PTR south = Va(SpbContext->SouthMap);

    ELISH_WR32(ELISH_TLMM_INTR_CFG(south, 39), ELISH_TLMM_LATCH_FALLING);
    ELISH_WR32(ELISH_TLMM_INTR_STATUS(south, 39), 0);
}

BOOLEAN
SpbIrqPending(
    _In_ SPB_CONTEXT *SpbContext
)
{
    ULONG_PTR south = Va(SpbContext->SouthMap);
    BOOLEAN latched = (ELISH_RD32(ELISH_TLMM_INTR_STATUS(south, 39)) & 1u) != 0;

    if (latched)
    {
        ELISH_WR32(ELISH_TLMM_INTR_STATUS(south, 39), 0);
    }
    return latched || (ELISH_RD32(ELISH_TLMM_IO(south, 39)) & 1u) == 0;
}

VOID
SpbTargetDeinitialize(
    IN WDFDEVICE FxDevice,
    IN SPB_CONTEXT* SpbContext
)
{
    UNREFERENCED_PARAMETER(FxDevice);

    if (SpbContext->SpbLock != NULL)
    {
        WdfObjectDelete(SpbContext->SpbLock);
        SpbContext->SpbLock = NULL;
    }
    if (SpbContext->TxBuffer != NULL)
    {
        ExFreePoolWithTag(SpbContext->TxBuffer, TOUCH_POOL_TAG);
        SpbContext->TxBuffer = NULL;
    }
    if (SpbContext->RxBuffer != NULL)
    {
        ExFreePoolWithTag(SpbContext->RxBuffer, TOUCH_POOL_TAG);
        SpbContext->RxBuffer = NULL;
    }
    if (SpbContext->GccMap != NULL)
    {
        MmUnmapIoSpace(SpbContext->GccMap, ELISH_GCC_SIZE);
        SpbContext->GccMap = NULL;
    }
    if (SpbContext->Se4Map != NULL)
    {
        MmUnmapIoSpace(SpbContext->Se4Map, ELISH_SE4_SIZE);
        SpbContext->Se4Map = NULL;
    }
    if (SpbContext->NorthMap != NULL)
    {
        MmUnmapIoSpace(SpbContext->NorthMap, ELISH_NORTH_SIZE);
        SpbContext->NorthMap = NULL;
    }
    if (SpbContext->SouthMap != NULL)
    {
        MmUnmapIoSpace(SpbContext->SouthMap, ELISH_SOUTH_SIZE);
        SpbContext->SouthMap = NULL;
    }
}

static PVOID
MapRegs(ULONGLONG Physical, SIZE_T Size)
{
    PHYSICAL_ADDRESS pa;

    pa.QuadPart = (LONGLONG)Physical;
    return MmMapIoSpaceEx(pa, Size, PAGE_READWRITE | PAGE_NOCACHE);
}

NTSTATUS
SpbTargetInitialize(
    IN WDFDEVICE FxDevice,
    IN SPB_CONTEXT* SpbContext
)
/*++
    Maps GCC, SE4 and the two TLMM tiles, votes the SE4 clocks, muxes the
    pins and puts SE4 in FIFO-mode SPI (mode 0, 4.8 MHz).
--*/
{
    ELISH_NT36_PROBE probe;
    NTSTATUS status;

    RtlZeroMemory(&probe, sizeof(probe));

    SpbContext->GccMap = MapRegs(ELISH_GCC_BASE, ELISH_GCC_SIZE);
    SpbContext->Se4Map = MapRegs(ELISH_SE4_BASE, ELISH_SE4_SIZE);
    SpbContext->NorthMap = MapRegs(ELISH_TLMM_NORTH_BASE, ELISH_NORTH_SIZE);
    SpbContext->SouthMap = MapRegs(ELISH_TLMM_SOUTH_BASE, ELISH_SOUTH_SIZE);
    SpbContext->TxBuffer = ExAllocatePoolWithTag(NonPagedPoolNx, ELISH_XFER_MAX, TOUCH_POOL_TAG);
    SpbContext->RxBuffer = ExAllocatePoolWithTag(NonPagedPoolNx, ELISH_XFER_MAX, TOUCH_POOL_TAG);
    if (SpbContext->GccMap == NULL || SpbContext->Se4Map == NULL ||
        SpbContext->NorthMap == NULL || SpbContext->SouthMap == NULL ||
        SpbContext->TxBuffer == NULL || SpbContext->RxBuffer == NULL)
    {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto exit;
    }

    status = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &SpbContext->SpbLock);
    if (!NT_SUCCESS(status))
    {
        goto exit;
    }

    if (ElishClocksOn(Va(SpbContext->GccMap), &probe) != 0)
    {
        Trace(TRACE_LEVEL_ERROR, TRACE_SPB, "elish: SE4 clocks off mask %x", probe.ClkOff);
        status = STATUS_DEVICE_NOT_READY;
        goto exit;
    }
    ElishPinsInit(Va(SpbContext->NorthMap), Va(SpbContext->SouthMap), &probe);
    if (ElishGeniInit(Va(SpbContext->Se4Map), &probe) != 0)
    {
        Trace(TRACE_LEVEL_ERROR, TRACE_SPB, "elish: SE4 is not SPI (fw %x)", probe.FwRevision);
        status = STATUS_DEVICE_CONFIGURATION_ERROR;
        goto exit;
    }
    status = STATUS_SUCCESS;

exit:
    if (!NT_SUCCESS(status))
    {
        SpbTargetDeinitialize(FxDevice, SpbContext);
    }
    return status;
}
