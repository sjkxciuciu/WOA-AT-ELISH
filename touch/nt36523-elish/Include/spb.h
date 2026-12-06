/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved. 
    Sample code. Dealpoint ID #843729.

    Module Name: 

        spb.h

    Abstract:

        This module contains the touch driver I2C helper definitions.

    Environment:
 
        Kernel Mode

    Revision History:

--*/

#pragma once

#include <wdm.h>
#include <wdf.h>

#define DEFAULT_SPB_BUFFER_SIZE 64

//
// elish: there is no Windows SPI or GPIO controller driver for SM8250, so the
// "SPB" layer drives QUPv3 SE4 (GENI SPI) and the TLMM pins directly through
// mapped registers, with the code proven in UEFI (ElishNt36Spi.h, v151).
// Every transfer is one chip-select cycle; a read returns the bytes from the
// third received one on (address phase + dummy), as the Novatek SPI protocol
// defines.
//

#define ELISH_XFER_MAX (64 * 1024 + 16)

typedef struct _SPB_CONTEXT
{
    PVOID GccMap;              // 0x00100000, 0x1F0000 bytes
    PVOID Se4Map;              // 0x00990000, 0x4000
    PVOID NorthMap;            // 0x0F900000, 0xC000 (gpio 8..11)
    PVOID SouthMap;            // 0x0F500000, 0x28000 (gpio 33, 39)
    PUCHAR TxBuffer;           // ELISH_XFER_MAX
    PUCHAR RxBuffer;           // ELISH_XFER_MAX
    WDFWAITLOCK SpbLock;
} SPB_CONTEXT;

// elish bring-up diagnostics: values under the device's hardware key
// (Enum\ACPI\NTTS3652\1\Device Parameters), read back offline from WinPE
// because the tablet has no other input or log channel yet.  PASSIVE_LEVEL.
VOID
ElishStatus(
    _In_ WDFDEVICE Device,
    _In_ PCWSTR Name,
    _In_ ULONG Value
    );

VOID
ElishStatusBinary(
    _In_ WDFDEVICE Device,
    _In_ PCWSTR Name,
    _In_reads_bytes_(Length) PVOID Data,
    _In_ ULONG Length
    );

// gpio39 (touch IRQ, falling edge): latch edges in TLMM without routing
// them to the GIC, then poll.  Pending = an edge was latched (and is now
// cleared) or the line is still low.
VOID
SpbIrqConfigure(
    _In_ SPB_CONTEXT *SpbContext
    );

BOOLEAN
SpbIrqPending(
    _In_ SPB_CONTEXT *SpbContext
    );

NTSTATUS 
SpbReadDataSynchronously(
    _In_ SPB_CONTEXT *SpbContext,
    _In_ UCHAR Address,
    _In_reads_bytes_(Length) PVOID Data,
    _In_ ULONG Length,
    IN BOOLEAN hack
    );

VOID
SpbTargetDeinitialize(
    IN WDFDEVICE FxDevice,
    IN SPB_CONTEXT *SpbContext
    );

NTSTATUS
SpbTargetInitialize(
    IN WDFDEVICE FxDevice,
    IN SPB_CONTEXT *SpbContext
    );

NTSTATUS
SpbWriteDataSynchronously(
    IN SPB_CONTEXT *SpbContext,
    IN UCHAR Address,
    IN PVOID Data,
    IN ULONG Length
    );
