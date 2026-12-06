/*++
      Copyright (c) Microsoft Corporation. All Rights Reserved.
      Sample code. Dealpoint ID #843729.

      Module Name:

            rmiinternal.c

      Abstract:

            Contains Synaptics initialization code

      Environment:

            Kernel mode

      Revision History:

--*/

#include <Cross Platform Shim\compat.h>
#include <spb.h>
#include <report.h>
#include <nt36xxx\ntinternal.h>
#include <nt36xxx\ntfwupdate.h>
#include <ntinternal.tmh>

NTSTATUS
Ft5xBuildFunctionsTable(
      IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft5xChangePage(
      IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext,
      IN int DesiredPage
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);
      UNREFERENCED_PARAMETER(DesiredPage);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft5xConfigureFunctions(
      IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext
)
{
    FT5X_CONTROLLER_CONTEXT* controller;
    controller = (FT5X_CONTROLLER_CONTEXT*)ControllerContext;
    
    LARGE_INTEGER delay = { 0 };

    unsigned char dataBuffer[7] = { 0, 0, 0, 0, 0, 0, 0 };
    
    delay.QuadPart = RELATIVE(MILLISECONDS(10));
    KeDelayExecutionThread(KernelMode, TRUE, &delay);

    nt36xxx_eng_reset(SpbContext);

    if (nt36xxx_bootloader_reset(SpbContext)) {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INTERRUPT,
            "Can't reset the nvt IC");
    }

    nt36xxx_set_page(SpbContext, NT36XXX_PAGE_CHIP_INFO);

    SpbReadDataSynchronously(SpbContext, SPI_READ_MASK(NT36XXX_PAGE_CHIP_INFO & NT36XXX_EVT_CHIPID), dataBuffer, sizeof(dataBuffer), FALSE);

    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_INTERRUPT,
        "TEST READ: %X %X %X %X %X %X %X",
        dataBuffer[0], dataBuffer[1], dataBuffer[2], dataBuffer[3], dataBuffer[4], dataBuffer[5], dataBuffer[6]);

    ElishStatusBinary(controller->FxDevice, L"ElishChipId", dataBuffer, sizeof(dataBuffer));

    //
    // elish: trim ID {20, xx, xx, 23, 65, 03} (v151).  Anything else means
    // the SPI path is wrong; do not download into an unknown chip.
    //
    if (dataBuffer[0] != 0x20 || dataBuffer[3] != 0x23 ||
        dataBuffer[4] != 0x65 || dataBuffer[5] != 0x03)
    {
        Trace(TRACE_LEVEL_ERROR, TRACE_INTERRUPT, "not an NT36523 trim ID");
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    //
    // elish: HOSTDL chip, the firmware lives in SRAM and must be downloaded
    // on every start (nabu had this commented out).
    //
    {
        NTSTATUS fwStatus = NVTLoadFirmwareFile(controller->FxDevice, SpbContext);
        unsigned char state;

        ElishStatus(controller->FxDevice, L"ElishFwStatus", (ULONG)fwStatus);
        if (!NT_SUCCESS(fwStatus))
        {
            Trace(TRACE_LEVEL_ERROR, TRACE_INTERRUPT, "firmware download failed - 0x%08lX", fwStatus);
            return fwStatus;
        }

        state = nvt_wait_fw_init(SpbContext);
        ElishStatus(controller->FxDevice, L"ElishFwState", state);
        Trace(TRACE_LEVEL_INFORMATION, TRACE_INTERRUPT, "fw reset state 0x%02X", state);
        if (state < 0xA0)
        {
            return STATUS_DEVICE_NOT_READY;
        }
    }

    nt36xxx_set_page(SpbContext, EVENT_BUF_ADDR);

    return STATUS_SUCCESS;
}

struct nt36xxx_abs_object {
    unsigned short x;
    unsigned short y;
    unsigned short z;
    unsigned char tm;
};

#define TOUCH_MAX_FINGER_NUM 10

NTSTATUS
Ft5xGetObjectStatusFromControllerF12(
      IN VOID* ControllerContext,
      IN SPB_CONTEXT* SpbContext,
      IN DETECTED_OBJECTS* Data
)
/*++

Routine Description:

      This routine reads raw touch messages from hardware. If there is
      no touch data available (if a non-touch interrupt fired), the
      function will not return success and no touch data was transferred.

Arguments:

      ControllerContext - Touch controller context
      SpbContext - A pointer to the current i2c context
      Data - A pointer to any returned F11 touch data

Return Value:

      NTSTATUS, where only success indicates data was returned

--*/
{
    NTSTATUS status;
    FT5X_CONTROLLER_CONTEXT* controller;
    controller = (FT5X_CONTROLLER_CONTEXT*)ControllerContext;

    struct nt36xxx_abs_object objd = { 0, 0, 0, 0 };
    struct nt36xxx_abs_object* obj = &objd;

    //enable TchTranslateToDisplayCoordinates in report.c

    unsigned char input_id = 0;
    unsigned char point[79];
    unsigned int ppos = 0;
    int i = 0;
    
    unsigned char pen_format_id = 0;
    unsigned short pen_x = 0;
    unsigned short pen_y = 0;
    unsigned short pen_pressure = 0;
    //unsigned short pen_distance = 0;
    char pen_tilt_x = 0;
    char pen_tilt_y = 0;
    unsigned char pen_btn1 = 0;

    unsigned short max_x = 1600, max_y = 2560;

    // elish: other accesses (fw state, pen command) move the page, so point it
    // back at the event buffer before every report read.
    nt36xxx_set_page(SpbContext, EVENT_BUF_ADDR);
    status = SpbReadDataSynchronously(SpbContext, 0, point, sizeof(point), TRUE);

    // elish diagnostics: keep the first 32 event frames' head in the registry.
    {
        static ULONG frames = 0;

        if (frames < 32)
        {
            frames++;
            ElishStatus(controller->FxDevice, L"ElishFrames", frames);
            ElishStatus(controller->FxDevice, L"ElishReadStatus", (ULONG)status);
            ElishStatusBinary(controller->FxDevice, L"ElishLastFrame", point, 16);
        }
    }

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INTERRUPT,
            "Error reading finger status data - 0x%08lX",
            status);

        goto exit;
    }

    //
    // elish v7: the HOSTDL firmware lives in SRAM.  After a touch watchdog
    // reset the event buffer reads 0xFD/0xFE (v6 diagnostics: ElishLastNonIdle
    // all FD on the boot where touch died), so do what Linux nt36xxx.c does in
    // nvt_wdt_fw_recovery(): after more than 10 such frames download the
    // firmware again.  0x77 frames (nvt_fw_recovery, ESD handshake) are
    // skipped.
    //
    {
        static ULONG wdtFrames = 0, recoveries = 0;
        BOOLEAN wdt = TRUE, esd = TRUE;
        int k;

        for (k = 0; k < 6; k++)
        {
            if (point[k] != 0xFD && point[k] != 0xFE)
                wdt = FALSE;
            if (point[k] != 0x77)
                esd = FALSE;
        }
        if (wdt)
        {
            if (++wdtFrames > 10)
            {
                NTSTATUS fwStatus;
                unsigned char state = 0;

                wdtFrames = 0;
                recoveries++;
                fwStatus = NVTLoadFirmwareFile(controller->FxDevice, SpbContext);
                if (NT_SUCCESS(fwStatus))
                    state = nvt_wait_fw_init(SpbContext);
                nt36xxx_set_page(SpbContext, EVENT_BUF_ADDR);
                ElishStatus(controller->FxDevice, L"ElishRecoveries", recoveries);
                ElishStatus(controller->FxDevice, L"ElishRecoverStatus", (ULONG)fwStatus);
                ElishStatus(controller->FxDevice, L"ElishRecoverState", state);
            }
            status = STATUS_DEVICE_NOT_READY;
            goto exit;
        }
        wdtFrames = 0;
        if (esd)
        {
            status = STATUS_DEVICE_NOT_READY;
            goto exit;
        }
    }

    for (i = 0; i < TOUCH_MAX_FINGER_NUM; i++) {
        ppos = 6 * i;
        input_id = point[ppos + 0] >> 3;
        if ((input_id == 0) || (input_id > TOUCH_MAX_FINGER_NUM))
            continue;

        if (((point[ppos] & 0x07) == 0x01) ||
            ((point[ppos] & 0x07) == 0x02)) {
            obj->x = (point[ppos + 1] << 4) +
                (point[ppos + 3] >> 4);
            obj->y = (point[ppos + 2] << 4) +
                (point[ppos + 3] & 0xf);
            if ((obj->x > max_x) ||
                (obj->y > max_y))
                continue;

            obj->tm = point[ppos + 4];
            if (obj->tm == 0)
                obj->tm = 1;

            obj->z = point[ppos + 5];
            // if (i < 2) {
            // 	obj->z += point[i + 63] << 8;
            // 	if (obj->z > TOUCH_MAX_PRESSURE)
            // 		obj->z = TOUCH_MAX_PRESSURE;
            // }

            Data->States[input_id-1] = OBJECT_STATE_FINGER_PRESENT_WITH_ACCURATE_POS;

            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_INTERRUPT,
                "TOUCH x: %d, y:%d",
                obj->x, obj->y);

            Data->Positions[input_id-1].X = obj->x;
            Data->Positions[input_id-1].Y = obj->y;
            //printf("x:%d y:%d point:%d\n", (int)obj->x, (int)obj->y, finger_cnt);
        }
    }
    
    // elish diagnostics (v5): v4 only kept the first 32 frames, all idle
    // (every 6-byte slot started with 0xFF).  Record frames where any slot is
    // not idle, and where a finger was actually parsed.
    {
        static ULONG nonIdle = 0, fingers = 0;
        BOOLEAN busy = FALSE, finger = FALSE;
        int k;

        for (k = 0; k < TOUCH_MAX_FINGER_NUM; k++)
        {
            if (point[6 * k] != 0xFF)
                busy = TRUE;
            if (Data->States[k] != OBJECT_STATE_NOT_PRESENT)
                finger = TRUE;
        }
        if (busy && (++nonIdle <= 16 || nonIdle % 64 == 0))
        {
            ElishStatus(controller->FxDevice, L"ElishNonIdleFrames", nonIdle);
            ElishStatusBinary(controller->FxDevice, L"ElishLastNonIdle", point, 24);
        }
        if (finger && (++fingers <= 16 || fingers % 64 == 0))
        {
            ElishStatus(controller->FxDevice, L"ElishFingerFrames", fingers);
            ElishStatus(controller->FxDevice, L"ElishLastXY",
                ((ULONG)obj->x << 16) | obj->y);
        }

        //
        // elish v9 (2026-11-21): a stuck controller.  On the D1b-3k boot (GPU
        // brought up ~38 s after boot, overlapping the touch firmware download)
        // the event buffer read the same non-idle, finger-less 79 bytes for the
        // whole session (0x9200 frames, ElishLastFrame == ElishLastNonIdle,
        // first slot byte 0x59), FwState 0xA1, no 0xFD/0xFE frames - so the v7
        // watchdog recovery never ran and touch was dead.  A real touch parses
        // as a finger and its frames change; a frame that stays byte-identical,
        // non-idle and finger-less for ~2 s (240 frames at ~120 Hz) means the
        // firmware in SRAM is bad: download it again (as the watchdog path
        // does), at most 8 times per boot.
        //
        {
            static unsigned char lastBad[24];
            static ULONG sameBad = 0, stuckRecoveries = 0;

            if (busy && !finger && RtlCompareMemory(point, lastBad, sizeof(lastBad)) == sizeof(lastBad))
            {
                sameBad++;
            }
            else
            {
                sameBad = 0;
                RtlCopyMemory(lastBad, point, sizeof(lastBad));
            }
            if (sameBad >= 240 && stuckRecoveries < 100)   /* >= 2 s apart, so ~100 tries cover minutes */
            {
                NTSTATUS fwStatus;
                unsigned char state = 0;

                sameBad = 0;
                stuckRecoveries++;
                fwStatus = NVTLoadFirmwareFile(controller->FxDevice, SpbContext);
                if (NT_SUCCESS(fwStatus))
                    state = nvt_wait_fw_init(SpbContext);
                nt36xxx_set_page(SpbContext, EVENT_BUF_ADDR);
                RtlFillMemory(lastBad, sizeof(lastBad), 0xFF);
                ElishStatus(controller->FxDevice, L"ElishStuckRecoveries", stuckRecoveries);
                ElishStatus(controller->FxDevice, L"ElishStuckRecoverStatus", (ULONG)fwStatus);
                ElishStatus(controller->FxDevice, L"ElishStuckRecoverState", state);
                status = STATUS_DEVICE_NOT_READY;
                goto exit;
            }
        }
    }

    pen_format_id = point[65];
    if (pen_format_id != 0xFF) {
        if (pen_format_id == 0x01) {
            pen_x = (point[66] << 8) + point[67];
            pen_y = (point[68] << 8) + point[69];
            if (pen_x >= max_x * 2 - 1) {
                pen_x -= 1;
            }
            if (pen_y >= max_y * 2 - 1) {
                pen_y -= 1;
            }
            pen_pressure = (point[70] << 8) + point[71];
            pen_tilt_x = point[72];
            pen_tilt_y = point[73];
            //pen_distance = (point[74] << 8) + point[75];
            pen_btn1 = point[76] & 0x01;
            //pen_btn2 = (unsigned int)((point[76] >> 1) & 0x01);
            
            //Data->States[10] = OBJECT_STATE_PEN_PRESENT_WITH_TIP;
            Data->States[10] = OBJECT_STATE_PEN_PRESENT_WITH_TIP;

            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_INTERRUPT,
                "PEN x: %d, y:%d, pressure:%d, tilt_x:%d, tilt_y:%d, btn1:%d",
                pen_x, pen_y, pen_pressure, pen_tilt_x, pen_tilt_y, pen_btn1);

            Data->PenPressure = pen_pressure;
            Data->Positions[10].X = pen_x;
            Data->Positions[10].Y = pen_y;
            Data->PenTiltX = pen_tilt_x;
            Data->PenTiltY = pen_tilt_y;
            Data->PenBarrelSwitch = pen_btn1;
        }
    }

exit:
    return status;
}

NTSTATUS
TchServiceObjectInterrupts(
      IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext,
      IN PREPORT_CONTEXT ReportContext
)
{
      NTSTATUS status = STATUS_SUCCESS;
      DETECTED_OBJECTS data;

      RtlZeroMemory(&data, sizeof(data));

      //
      // See if new touch data is available
      //
      status = Ft5xGetObjectStatusFromControllerF12(
            ControllerContext,
            SpbContext,
            &data
      );

      if (!NT_SUCCESS(status))
      {
            Trace(
                  TRACE_LEVEL_VERBOSE,
                  TRACE_SAMPLES,
                  "No object data to report - 0x%08lX",
                  status);

            goto exit;
      }

      status = ReportObjects(
            ReportContext,
            data);

      // elish diagnostics (v5): outcome of every report that carried contacts.
      if (status != STATUS_NO_DATA_DETECTED)
      {
            static ULONG reports = 0;

            if (++reports <= 16 || reports % 64 == 0)
            {
                  ElishStatus(ControllerContext->FxDevice, L"ElishReports", reports);
                  ElishStatus(ControllerContext->FxDevice, L"ElishReportStatus", (ULONG)status);
            }
      }

      if (!NT_SUCCESS(status))
      {
            Trace(
                  TRACE_LEVEL_VERBOSE,
                  TRACE_SAMPLES,
                  "Error while reporting objects - 0x%08lX",
                  status);

            goto exit;
      }

exit:
      return status;
}


NTSTATUS
Ft5xServiceInterrupts(
      IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext,
      IN PREPORT_CONTEXT ReportContext
)
{
      NTSTATUS status = STATUS_SUCCESS;

      TchServiceObjectInterrupts(ControllerContext, SpbContext, ReportContext);

      return status;
}

NTSTATUS
Ft5xSetReportingFlagsF12(
    IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR NewMode,
    OUT UCHAR* OldMode
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);
      UNREFERENCED_PARAMETER(NewMode);
      UNREFERENCED_PARAMETER(OldMode);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft5xChangeChargerConnectedState(
    IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR ChargerConnectedState
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);
      UNREFERENCED_PARAMETER(ChargerConnectedState);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft5xChangeSleepState(
    IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR SleepState
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);
      UNREFERENCED_PARAMETER(SleepState);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft5xGetFirmwareVersion(
    IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft5xCheckInterrupts(
    IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN ULONG* InterruptStatus
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);
      UNREFERENCED_PARAMETER(InterruptStatus);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft5xConfigureInterruptEnable(
    IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext
)
{
      UNREFERENCED_PARAMETER(SpbContext);
      UNREFERENCED_PARAMETER(ControllerContext);

      return STATUS_SUCCESS;
}