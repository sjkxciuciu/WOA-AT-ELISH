/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved.
    Copyright (c) Bingxing Wang. All Rights Reserved.
    Copyright (c) LumiaWoA authors. All Rights Reserved.

    Module Name:

        device.c

    Abstract:

        Code for handling WDF device-specific requests

    Environment:

        Kernel mode

    Revision History:

--*/

#include <internal.h>
#include <controller.h>
#include <device.h>
#include <spb.h>
//#include <FocalTechTouchDriverETW.h>
#include <idle.h>
#include <hid.h>
#include <gpio.h>
#include <device.h>
#include <nt36xxx/ntinternal.h>
#include <nt36xxx/ntfwupdate.h>   /* v10: firmware reload from the poll thread */
#include <report.h>
#include <touch_power/touch_power.h>
#include <device.tmh>

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, OnD0Exit)
#endif

static NTSTATUS
ElishOpenStatusKey(
    _In_ WDFDEVICE Device,
    _Out_ WDFKEY *Key
)
{
    return WdfDeviceOpenRegistryKey(Device, PLUGPLAY_REGKEY_DEVICE,
        KEY_WRITE, WDF_NO_OBJECT_ATTRIBUTES, Key);
}

VOID
ElishStatus(
    _In_ WDFDEVICE Device,
    _In_ PCWSTR Name,
    _In_ ULONG Value
)
{
    WDFKEY key;
    UNICODE_STRING name;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        !NT_SUCCESS(ElishOpenStatusKey(Device, &key)))
    {
        return;
    }
    RtlInitUnicodeString(&name, Name);
    WdfRegistryAssignULong(key, &name, Value);
    WdfRegistryClose(key);
}

VOID
ElishStatusBinary(
    _In_ WDFDEVICE Device,
    _In_ PCWSTR Name,
    _In_reads_bytes_(Length) PVOID Data,
    _In_ ULONG Length
)
{
    WDFKEY key;
    UNICODE_STRING name;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        !NT_SUCCESS(ElishOpenStatusKey(Device, &key)))
    {
        return;
    }
    RtlInitUnicodeString(&name, Name);
    WdfRegistryAssignValue(key, &name, REG_BINARY, Length, Data);
    WdfRegistryClose(key);
}

// v9 (2026-11-21): the v8 Wi-Fi diagnostics (SMMU / PCIe register reads from the touch poll
// thread) are compiled out; elish_wifidiag.c is parked as elish_wifidiag.c.off.
#define ELISH_WIFIDIAG 0
#if ELISH_WIFIDIAG
VOID ElishWifiDiagStart(VOID);
VOID ElishWifiDiagStop(VOID);
VOID ElishWifiDiagSnapshot(WDFDEVICE Dev, PVOID GccMap, ULONG Count);
#endif

VOID
ElishPollThread(
    IN PVOID Context
)
/*++

  Routine Description:

    elish replacement for the passive-level ISR: every 8 ms, if the
    controller pulled gpio39 (latched by TLMM) service it exactly as the
    ISR did.  Runs from OnPrepareHardware until OnReleaseHardware.

--*/
{
    PDEVICE_EXTENSION devContext = (PDEVICE_EXTENSION)Context;
    LARGE_INTEGER period;
    ULONG loops = 0, irqs = 0, written = 0, wdiag = 0;

    period.QuadPart = -80000;   // 8 ms
    ElishStatus(devContext->FxDevice, L"ElishPollRunning", 1);
#if ELISH_WIFIDIAG
    ElishWifiDiagStart();
#endif
    UNREFERENCED_PARAMETER(wdiag);

    while (KeWaitForSingleObject(&devContext->PollStop, Executive, KernelMode,
               FALSE, &period) == STATUS_TIMEOUT)
    {
#if ELISH_WIFIDIAG
        // Wi-Fi diagnostics (elish_wifidiag.c): every ~4 s for the first
        // 10 minutes, so the Code 10 start attempt is covered.
        if (loops % 512 == 0 && wdiag < 150)
        {
            ElishWifiDiagSnapshot(devContext->FxDevice,
                devContext->I2CContext.GccMap, ++wdiag);
        }
#endif


        // Diagnostics: publish the IRQ count every ~2 s while it changes.
        if (++loops % 256 == 0 && irqs != written)
        {
            written = irqs;
            ElishStatus(devContext->FxDevice, L"ElishIrqCount", irqs);
        }

        //
        // v10 (2026-11-21): a silent controller.  The firmware reports ~120 frames a
        // second even with no finger; on the D1b-4a boot the IRQs stopped for good
        // ~15 s after the driver started (ElishIrqCount 0x6d3, frames idle and valid
        // until then) - about when the PEP brought the GPU up - and nothing ever
        // recovered (the frame-based recoveries need frames).  After 2 s without an
        // IRQ download the firmware again; up to 60 times per boot, at least 2 s
        // apart (the silence has to build up again each time).
        //
        {
            static ULONG lastIrqs = 0, quietLoops = 0, silentRecoveries = 0;

            if (irqs != lastIrqs)
            {
                lastIrqs = irqs;
                quietLoops = 0;
            }
            else if (devContext->DiagnosticMode == FALSE && ++quietLoops >= 250 &&
                     irqs > 0 && silentRecoveries < 60)
            {
                NTSTATUS fwStatus;
                unsigned char state = 0;

                quietLoops = 0;
                silentRecoveries++;
                fwStatus = NVTLoadFirmwareFile(devContext->FxDevice, &devContext->I2CContext);
                if (NT_SUCCESS(fwStatus))
                    state = nvt_wait_fw_init(&devContext->I2CContext);
                nt36xxx_set_page(&devContext->I2CContext, EVENT_BUF_ADDR);
                ElishStatus(devContext->FxDevice, L"ElishSilentRecoveries", silentRecoveries);
                ElishStatus(devContext->FxDevice, L"ElishSilentRecoverStatus", (ULONG)fwStatus);
                ElishStatus(devContext->FxDevice, L"ElishSilentRecoverState", state);
                ElishStatus(devContext->FxDevice, L"ElishSilentAtIrq", irqs);
            }
        }

        if (devContext->DiagnosticMode != FALSE ||
            !SpbIrqPending(&devContext->I2CContext))
        {
            continue;
        }

        irqs++;
        Ft5xServiceInterrupts(
            devContext->TouchContext,
            &devContext->I2CContext,
            &devContext->ReportContext);
    }

#if ELISH_WIFIDIAG
    ElishWifiDiagStop();
#endif
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NTSTATUS
OnD0Entry(
    IN WDFDEVICE Device,
    IN WDF_POWER_DEVICE_STATE PreviousState
)
/*++

Routine Description:

    This routine will power on the hardware

Arguments:

    Device - WDF device to power on
    PreviousState - Prior power state

Return Value:

    NTSTATUS indicating success or failure

*/
{
    NTSTATUS status;
    PDEVICE_EXTENSION devContext;

    devContext = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(PreviousState);

    status = TchWakeDevice(devContext->TouchContext, &devContext->I2CContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "Error setting device to D0 - 0x%08lX",
            status);
    }

    //
    // N.B. This FT5X chip's IRQ is level-triggered, but cannot be enabled in
    //      ACPI until passive-level interrupt handling is added to the driver.
    //      Service chip in case we missed an edge during D3 or boot-up.
    //
    devContext->ServiceInterruptsAfterD0Entry = TRUE;

    //
    // Complete any pending Idle IRPs
    //
    TchCompleteIdleIrp(devContext);

    return status;
}

NTSTATUS
OnD0Exit(
    IN WDFDEVICE Device,
    IN WDF_POWER_DEVICE_STATE TargetState
)
/*++

Routine Description:

    This routine will power down the hardware

Arguments:

    Device - WDF device to power off

    PreviousState - Prior power state

Return Value:

    NTSTATUS indicating success or failure

*/
{
    NTSTATUS status;
    PDEVICE_EXTENSION devContext;

    PAGED_CODE();

    devContext = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(TargetState);

    status = TchStandbyDevice(devContext->TouchContext, &devContext->I2CContext, &devContext->ReportContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "Error exiting D0 - 0x%08lX", 
            status);
    }

    return status;
}

NTSTATUS GetGPIO(WDFIOTARGET gpio, unsigned char* value)
{
    NTSTATUS status = STATUS_SUCCESS;
    WDF_MEMORY_DESCRIPTOR outputDescriptor;

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outputDescriptor, value, 1);

    status = WdfIoTargetSendIoctlSynchronously(gpio, NULL, IOCTL_GPIO_READ_PINS, NULL, &outputDescriptor, NULL, NULL);

    return status;
}

NTSTATUS SetGPIO(WDFIOTARGET gpio, unsigned char* value)
{
    NTSTATUS status = STATUS_SUCCESS;
    WDF_MEMORY_DESCRIPTOR inputDescriptor, outputDescriptor;

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inputDescriptor, value, 1);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outputDescriptor, value, 1);

    status = WdfIoTargetSendIoctlSynchronously(gpio, NULL, IOCTL_GPIO_WRITE_PINS, &inputDescriptor, &outputDescriptor, NULL, NULL);

    return status;
}

NTSTATUS OpenIOTarget(PDEVICE_EXTENSION ctx, LARGE_INTEGER res, ACCESS_MASK use, WDFIOTARGET* target)
{
    NTSTATUS status = STATUS_SUCCESS;
    WDF_OBJECT_ATTRIBUTES ObjectAttributes;
    WDF_IO_TARGET_OPEN_PARAMS OpenParams;
    UNICODE_STRING ReadString;
    WCHAR ReadStringBuffer[260];

    Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "OpenIOTarget Entry");

    RtlInitEmptyUnicodeString(&ReadString,
        ReadStringBuffer,
        sizeof(ReadStringBuffer));

    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(&ReadString,
        res.LowPart,
        res.HighPart);
    if (!NT_SUCCESS(status)) {
        Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "RESOURCE_HUB_CREATE_PATH_FROM_ID failed 0x%x", status);
        goto Exit;
    }

    WDF_OBJECT_ATTRIBUTES_INIT(&ObjectAttributes);
    ObjectAttributes.ParentObject = ctx->FxDevice;

    status = WdfIoTargetCreate(ctx->FxDevice, &ObjectAttributes, target);
    if (!NT_SUCCESS(status)) {
        Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "WdfIoTargetCreate failed 0x%x", status);
        goto Exit;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&OpenParams, &ReadString, use);
    status = WdfIoTargetOpen(*target, &OpenParams);
    if (!NT_SUCCESS(status)) {
        Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "WdfIoTargetOpen failed 0x%x", status);
        goto Exit;
    }

Exit:
    Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "OpenIOTarget Exit");
    return status;
}

NTSTATUS
OnPrepareHardware(
    IN WDFDEVICE FxDevice,
    IN WDFCMRESLIST FxResourcesRaw,
    IN WDFCMRESLIST FxResourcesTranslated
)
/*++

  Routine Description:

    This routine is called by the PnP manager and supplies thie device instance
    with it's SPB resources (CmResourceTypeConnection) needed to find the I2C
    driver.

  Arguments:

    FxDevice - a handle to the framework device object
    FxResourcesRaw - list of translated hardware resources that
        the PnP manager has assigned to the device
    FxResourcesTranslated - list of raw hardware resources that
        the PnP manager has assigned to the device

  Return Value:

    NTSTATUS indicating sucess or failure

--*/
{
    NTSTATUS status;
    PDEVICE_EXTENSION devContext;
    HANDLE thread;

    UNREFERENCED_PARAMETER(FxResourcesRaw);
    UNREFERENCED_PARAMETER(FxResourcesTranslated);

    devContext = GetDeviceContext(FxDevice);

    //
    // elish diagnostics (v6): touch worked on one boot and not the next, and
    // v5's counters could not tell the boots apart.  Number each start and
    // reset the per-boot counters before anything else is recorded.
    //
    {
        WDFKEY key;
        UNICODE_STRING name;
        ULONG boots = 0;

        if (NT_SUCCESS(WdfDeviceOpenRegistryKey(FxDevice, PLUGPLAY_REGKEY_DEVICE,
                KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key)))
        {
            RtlInitUnicodeString(&name, L"ElishBootCount");
            WdfRegistryQueryULong(key, &name, &boots);
            WdfRegistryClose(key);
        }
        ElishStatus(FxDevice, L"ElishBootCount", boots + 1);
        ElishStatus(FxDevice, L"ElishIrqCount", 0);
        ElishStatus(FxDevice, L"ElishFrames", 0);
        ElishStatus(FxDevice, L"ElishNonIdleFrames", 0);
        ElishStatus(FxDevice, L"ElishFingerFrames", 0);
        ElishStatus(FxDevice, L"ElishReports", 0);
        ElishStatus(FxDevice, L"ElishRecoveries", 0);
        ElishStatus(FxDevice, L"ElishFwState", 0);
        ElishStatus(FxDevice, L"ElishStage", 0);
    }

    ElishStatus(FxDevice, L"ElishStage", 1);

    //
    // elish: the ACPI node carries no resources.  The touch reset line
    // (gpio33) stays an input with pull-up, as in Android, and SPI goes
    // straight to QUPv3 SE4 (see spb.c).
    //
    // Initialize Spb so the driver can issue reads/writes
    //
    status = SpbTargetInitialize(FxDevice, &devContext->I2CContext);
    ElishStatus(FxDevice, L"ElishSpiStatus", (ULONG)status);
    ElishStatus(FxDevice, L"ElishStage", 2);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error in Spb initialization - 0x%08lX", 
            status);

        goto exit;
    }

    //
    // Initialize Touch Power so the driver can issue power state changes
    //
    status = PowerInitialize(FxDevice);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error in touch power initialization - 0x%08lX",
            status);

        goto exit;
    }

    //
    // Get screen properties and populate context
    //
    TchGetScreenProperties(&devContext->ReportContext.Props);

    //
    // Prepare the hardware for touch scanning
    //
    status = TchAllocateContext(&devContext->TouchContext, FxDevice);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error allocating touch context - 0x%08lX", 
            status);

        goto exit;
    }

    //
    // Fetch controller settings from registry
    //
    status = TchRegistryGetControllerSettings(
        devContext->TouchContext,
        devContext->FxDevice);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error retrieving controller settings from registry - 0x%08lX",
            status);

        goto exit;
    }

    //
    // Configure the timer for continuous simulation on synaptics hardware that doesn't support it
    //
    status = ReportConfigureContinuousSimulationTimer(devContext->FxDevice);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error configuring continuous timer - 0x%08lX",
            status);

        goto exit;
    }

    //
    // Start the controller
    //
    ElishStatus(FxDevice, L"ElishStage", 3);
    status = TchStartDevice(devContext->TouchContext, &devContext->I2CContext);
    ElishStatus(FxDevice, L"ElishStartStatus", (ULONG)status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error starting touch device - 0x%08lX",
            status);

        goto exit;
    }

    //
    // elish: start polling the latched touch IRQ (replaces WdfInterrupt).
    //
    SpbIrqConfigure(&devContext->I2CContext);
    KeClearEvent(&devContext->PollStop);
    status = PsCreateSystemThread(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL,
        ElishPollThread, devContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error creating poll thread - 0x%08lX",
            status);

        goto exit;
    }

    ObReferenceObjectByHandle(thread, THREAD_ALL_ACCESS, NULL, KernelMode,
        (PVOID *)&devContext->PollThread, NULL);
    ZwClose(thread);
    ElishStatus(FxDevice, L"ElishStage", 4);

    status = PoRegisterPowerSettingCallback(
        NULL,
        &GUID_ACDC_POWER_SOURCE,
        TchPowerSettingCallback,
        devContext,
        &devContext->PoFxPowerSettingCallbackHandle1
    );

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error registering power setting callback (1) - 0x%08lX",
            status);

        goto exit;
    }

    status = PoRegisterPowerSettingCallback(
        NULL,
        &GUID_CONSOLE_DISPLAY_STATE,
        TchPowerSettingCallback,
        devContext,
        &devContext->PoFxPowerSettingCallbackHandle2
    );

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error registering power setting callback (2) - 0x%08lX",
            status);

        goto exit;
    }

exit:

    ElishStatus(FxDevice, L"ElishPrepareStatus", (ULONG)status);
    return status;
}

NTSTATUS
OnReleaseHardware(
    IN WDFDEVICE FxDevice,
    IN WDFCMRESLIST FxResourcesTranslated
)
/*++

  Routine Description:

    This routine cleans up any resources provided.

  Arguments:

    FxDevice - a handle to the framework device object
    FxResourcesRaw - list of translated hardware resources that
        the PnP manager has assigned to the device
    FxResourcesTranslated - list of raw hardware resources that
        the PnP manager has assigned to the device

  Return Value:

    NTSTATUS indicating sucesss or failure

--*/
{
    NTSTATUS status;
    PDEVICE_EXTENSION devContext;

    UNREFERENCED_PARAMETER(FxResourcesTranslated);

    devContext = GetDeviceContext(FxDevice);

    if (devContext->PollThread != NULL)
    {
        KeSetEvent(&devContext->PollStop, IO_NO_INCREMENT, FALSE);
        KeWaitForSingleObject(devContext->PollThread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(devContext->PollThread);
        devContext->PollThread = NULL;
    }

    status = PoUnregisterPowerSettingCallback(
        devContext->PoFxPowerSettingCallbackHandle1
    );

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error unregistering power setting callback - 0x%08lX",
            status);
    }

    status = PoUnregisterPowerSettingCallback(
        devContext->PoFxPowerSettingCallbackHandle2
    );

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error unregistering power setting callback - 0x%08lX",
            status);
    }

    status = TchStopDevice(devContext->TouchContext, &devContext->I2CContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_PNP,
            "Error stopping device - 0x%08lX",
            status);   
    }

    status = TchFreeContext(devContext->TouchContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_PNP,
            "Error freeing touch context - 0x%08lX",
            status);   
    }

    //EventUnregisterMicrosoft_WindowsPhone_TouchMiniDriver();

    //
    // DeInitialize Touch Power
    //
    status = PowerDeInitialize(FxDevice);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error in touch power deinitialization - 0x%08lX",
            status);
    }

    SpbTargetDeinitialize(FxDevice, &GetDeviceContext(FxDevice)->I2CContext);

    return status;
}

