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

#ifdef MUYU_THP
#include <stdlib.h>

static NTSTATUS MuyuReadFrame(FT5X_CONTROLLER_CONTEXT *controller, SPB_CONTEXT *bus)
{
    ULONG length = controller->ShortRun >= MUYU_SHORT_CONFIRM ? MUYU_SHORT_BYTES : MUYU_FRAME_BYTES;
    NTSTATUS status = nt36xxx_set_page(bus, EVENT_BUF_ADDR);
    BOOLEAN retryShort = FALSE;
    controller->LastFrameBytes = 0;
    if (NT_SUCCESS(status)) {
        if (length == MUYU_SHORT_BYTES)
            ++controller->ShortReads;
        status = SpbReadDataSynchronously(bus, 0, controller->EventBuffer, length, TRUE);
        retryShort = length == MUYU_SHORT_BYTES && status == STATUS_DEVICE_DATA_ERROR &&
            controller->ShortStreak >= MUYU_SHORT_CONFIRM;
    }
    if (NT_SUCCESS(status) && !MuyuValidHeader(controller->EventBuffer, length))
        status = STATUS_DEVICE_PROTOCOL_ERROR;
    if (!NT_SUCCESS(status)) {
        if (length == MUYU_SHORT_BYTES) {
            ++controller->ShortFallbacks;
            controller->LastShortStatus = (ULONG)status;
        }
        controller->ShortRun = 0;
        controller->ShortStreak = 0;
        controller->ReconfirmShort = retryShort;
        return status;
    }
    controller->LastFrameBytes = length;
    if (length == MUYU_FRAME_BYTES) {
        if (!MuyuShortTouch(controller->EventBuffer))
            controller->ShortRun = 0;
        else if (controller->ReconfirmShort) {
            controller->ShortRun = MUYU_SHORT_CONFIRM;
            ++controller->FastRecoveries;
        } else if (controller->ShortRun < MUYU_SHORT_CONFIRM)
            ++controller->ShortRun;
        controller->ReconfirmShort = FALSE;
    } else if (controller->ShortStreak < MUYU_SHORT_CONFIRM)
        ++controller->ShortStreak;
    return status;
}

static void MuyuBeginContact(FT5X_CONTROLLER_CONTEXT *controller, int startup)
{
    WDFKEY key;
    UNICODE_STRING request = RTL_CONSTANT_STRING(L"CalTarget");
    UNICODE_STRING mapping = RTL_CONSTANT_STRING(L"CalMatrix");
    MUYU_CALIBRATION calibration;
    ULONG size, type, target;

    controller->CalTarget = 0;
    controller->CalSamples = 0;
    controller->CalSumX = 0;
    controller->CalSumY = 0;
    if (controller->Matrix.calibration.version || KeGetCurrentIrql() != PASSIVE_LEVEL ||
        !NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfGetDriver(), KEY_QUERY_VALUE,
            WDF_NO_OBJECT_ATTRIBUTES, &key)))
        return;
    if (NT_SUCCESS(WdfRegistryQueryValue(key, &mapping, sizeof(calibration), &calibration, &size, &type)) &&
        type == REG_BINARY && size == sizeof(calibration) && MuyuValidCalibration(&calibration)) {
        controller->Matrix.calibration = calibration;
        RtlZeroMemory(controller->Matrix.slots, sizeof(controller->Matrix.slots));
        if (!startup)
            MuyuDecode(&controller->Matrix, controller->EventBuffer, controller->LastFrameBytes);
        MuyuRecord(L"CalApplied", 1);
    } else if (!startup && NT_SUCCESS(WdfRegistryQueryULong(key, &request, &target)) && target >= 1 && target <= 5) {
        controller->CalTarget = target;
    }
    WdfRegistryClose(key);
}

static void MuyuSampleContact(FT5X_CONTROLLER_CONTEXT *controller)
{
    MUYU_POINT *point = NULL;
    unsigned count = 0;
    for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot) {
        if (controller->Matrix.slots[slot].active) {
            point = &controller->Matrix.slots[slot];
            ++count;
        }
    }
    if (count && !controller->ContactDown)
        MuyuBeginContact(controller, 0);
    controller->ContactDown = count != 0;
    if (!controller->CalTarget)
        return;
    ULONG samples = controller->CalSamples;
    if (!count) {
        if (samples >= 2)
            MuyuRecord(L"CalSample", (controller->CalTarget << 24) |
                ((controller->CalSumY / samples) << 12) | (controller->CalSumX / samples));
        controller->CalTarget = 0;
    } else if (count != 1 || (samples &&
        (abs(point->horizontal - (int)(controller->CalSumX / samples)) > 90 ||
         abs(point->vertical - (int)(controller->CalSumY / samples)) > 90))) {
        controller->CalTarget = 0;
    } else if (samples < 8) {
        controller->CalSumX += point->horizontal;
        controller->CalSumY += point->vertical;
        controller->CalSamples++;
    }
}
#endif

NTSTATUS
Ft5xConfigureFunctions(
      IN FT5X_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext
)
{
    FT5X_CONTROLLER_CONTEXT* controller;
    controller = (FT5X_CONTROLLER_CONTEXT*)ControllerContext;
    
    LARGE_INTEGER delay = { 0 };

    delay.QuadPart = RELATIVE(MILLISECONDS(10));
    KeDelayExecutionThread(KernelMode, TRUE, &delay);

#ifdef MUYU_THP
    MuyuResetReadMode(controller);
    NTSTATUS status = nt36xxx_eng_reset(SpbContext);
    if (!NT_SUCCESS(status))
        return status;
    MuyuRecord(L"Stage", 6);
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        unsigned char identity[10] = {0};
        status = nt36xxx_bootloader_reset(SpbContext);
        if (NT_SUCCESS(status))
            status = nt36xxx_set_page(SpbContext, NT36XXX_PAGE_CHIP_INFO);
        if (NT_SUCCESS(status))
            status = SpbReadDataSynchronously(SpbContext, 0, identity, sizeof(identity), TRUE);
        if (!NT_SUCCESS(status))
            continue;
        MuyuRecord(L"Chip", ((ULONG)identity[4] << 24) | ((ULONG)identity[7] << 16) |
            ((ULONG)identity[8] << 8) | identity[9]);
        if (identity[4] == 0x0e && identity[7] == 0x32 && identity[8] == 0x65 && identity[9] == 0x03)
            break;
        status = STATUS_DEVICE_HARDWARE_ERROR;
    }
    if (!NT_SUCCESS(status))
        return status;
    MuyuRecord(L"Stage", 7);
    status = NVTLoadFirmwareFile(controller->FxDevice, SpbContext);
    if (!NT_SUCCESS(status))
        return status;
    MuyuRecord(L"Stage", 9);
    delay.QuadPart = RELATIVE(MILLISECONDS(25));
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
        status = MuyuReadFrame(controller, SpbContext);
        if (status != STATUS_DEVICE_PROTOCOL_ERROR && status != STATUS_DEVICE_DATA_ERROR)
            break;
    }
    if (NT_SUCCESS(status) || status == STATUS_DEVICE_PROTOCOL_ERROR)
        MuyuRecord(L"Header", *(UNALIGNED ULONG *)controller->EventBuffer);
    if (NT_SUCCESS(status)) {
        MuyuRecord(L"CalApplied", controller->Matrix.calibration.version != 0);
        MuyuBeginContact(controller, 1);
        MuyuRecord(L"Stage", 10);
    }
    return status;
#else
    unsigned char dataBuffer[7] = {0};
    nt36xxx_eng_reset(SpbContext);

    //todo not needed?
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

    return NVTLoadFirmwareFile(controller->FxDevice, SpbContext);
#endif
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

#ifdef MUYU_THP
    WdfWaitLockAcquire(controller->ControllerLock, NULL);
    status = MuyuReadFrame(controller, SpbContext);
    if (NT_SUCCESS(status) && MuyuHasPenPacket(controller->EventBuffer)) {
        ++controller->PenFrames;
        status = STATUS_NO_DATA_DETECTED;
    }
    if (NT_SUCCESS(status)) {
        ULONG64 counter;
        ULONGLONG now = KeQueryInterruptTimePrecise(&counter);
        ULONGLONG elapsed = controller->LastSample ? (now - controller->LastSample) / 10 : 0;
        controller->Matrix.elapsedUs = elapsed > 0xffffffffULL ? 0xffffffffU : (ULONG)elapsed;
        MuyuDecodeValid(&controller->Matrix, controller->EventBuffer, controller->InvalidFrames);
        controller->InvalidFrames = 0;
        MuyuSampleContact(controller);
        if (!controller->ContactDown) {
            controller->LastSample = 0;
            controller->BadGapPending = FALSE;
        }
        for (unsigned slot = 0; slot < MUYU_CONTACTS; ++slot) {
            MUYU_POINT *contact = &controller->Matrix.slots[slot];
            if (contact->active) {
                if (!contact->missed) {
                    if (controller->BadGapPending && controller->Matrix.elapsedUs > controller->MaxBadGapUs)
                        controller->MaxBadGapUs = controller->Matrix.elapsedUs;
                    controller->BadGapPending = FALSE;
                    controller->LastSample = now;
                }
                Data->States[slot] = OBJECT_STATE_FINGER_PRESENT_WITH_ACCURATE_POS;
                Data->Positions[slot].X = contact->horizontal;
                Data->Positions[slot].Y = contact->vertical;
            }
        }
    } else {
        if (status != STATUS_NO_DATA_DETECTED) {
            controller->BadFrames++;
            if (controller->ContactDown) {
                ++controller->ActiveBadFrames;
                controller->BadGapPending = TRUE;
            }
        }
        if (controller->InvalidFrames < 3 && ++controller->InvalidFrames == 3) {
            if (controller->ContactDown)
                ++controller->ForcedLifts;
            controller->LastSample = 0;
            controller->BadGapPending = FALSE;
            RtlZeroMemory(controller->Matrix.slots, sizeof(controller->Matrix.slots));
            controller->ContactDown = FALSE;
            controller->CalTarget = 0;
        }
        if (controller->InvalidFrames >= 3 && controller->Matrix.hidSlots)
            status = STATUS_SUCCESS;
    }
    WdfWaitLockRelease(controller->ControllerLock);
    return status;
#else
    struct nt36xxx_abs_object objd = { 0, 0, 0, 0 };
    struct nt36xxx_abs_object* obj = &objd;

    //enable TchTranslateToDisplayCoordinates in report.c

    unsigned char input_id = 0;
    unsigned char *point = controller->EventBuffer;
    unsigned char fw_state[7];
    unsigned int ppos = 0;
    int i = 0;
    int finger_cnt = 0;
    BOOLEAN crashed = TRUE;
    
#if 0
    unsigned char pen_format_id = 0;
    unsigned short pen_x = 0;
    unsigned short pen_y = 0;
    unsigned short pen_pressure = 0;
    //unsigned short pen_distance = 0;
    char pen_tilt_x = 0;
    char pen_tilt_y = 0;
    unsigned char pen_btn1 = 0;
#endif

    unsigned short max_x = 3200, max_y = 2136;

    WdfWaitLockAcquire(controller->ControllerLock, NULL);

    nt36xxx_set_page(SpbContext, 0x117700);

    status = SpbReadDataSynchronously(SpbContext, 0, point, 0x40 + 760, TRUE);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INTERRUPT,
            "Error reading finger status data - 0x%08lX",
            status);

        goto exit;
    }

    nt36xxx_set_page(SpbContext, EVENT_BUF_ADDR);

    SpbReadDataSynchronously(SpbContext, 0, fw_state, sizeof(fw_state), TRUE);

    for (i = 0; i < 7; i++) {
        if ((fw_state[i] != 0xFD) && (fw_state[i] != 0xFE)) {
            crashed = FALSE;
            break;
        }
    }

    if (crashed) {
        //Will happen on current Pad 6S Pro fw when palm is detected...
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INTERRUPT,
            "FW crash detected! Restaring MCU...");
        NVTLoadFirmwareFile(controller->FxDevice, SpbContext);
        goto exit;
    }

    for (i = 0; i < TOUCH_MAX_FINGER_NUM; i++) {
        ppos = 0x40 + 0x4c * i;
        input_id = (unsigned char)i;
        if (point[ppos] & 0x07) {
            obj->x = (point[ppos + 9] << 8) + (point[ppos + 8]);
            obj->y = (point[ppos + 11] << 8) + (point[ppos + 10]);
            if ((obj->x > max_x) ||
                (obj->y > max_y))
                continue;

            obj->tm = (point[ppos + 25] << 8) + (point[ppos + 24]);
            obj->z = (point[ppos + 61] << 8) + (point[ppos + 60]);

            Data->States[input_id] = OBJECT_STATE_FINGER_PRESENT_WITH_ACCURATE_POS;

            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_INTERRUPT,
                "TOUCH x: %d, y:%d",
                obj->x, obj->y);

            Data->Positions[input_id].X = obj->x;
            Data->Positions[input_id].Y = obj->y;
            //printf("x:%d y:%d point:%d\n", (int)obj->x, (int)obj->y, finger_cnt);

            finger_cnt++;
        }
    }

    if (!finger_cnt)
        nvt_set_custom_cmd(SpbContext, 0x01, 0x02);
    
#if 0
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
#endif

exit:
    WdfWaitLockRelease(controller->ControllerLock);
    return status;
#endif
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

#ifdef MUYU_THP
      ControllerContext->Matrix.hidSlots = ReportContext->Cache.SlotValid;
#endif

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

      if (!NT_SUCCESS(status))
      {
#ifdef MUYU_THP
            if (status != STATUS_NO_DATA_DETECTED)
                  ControllerContext->ReportErrors++;
#endif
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
      return TchServiceObjectInterrupts(ControllerContext, SpbContext, ReportContext);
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
