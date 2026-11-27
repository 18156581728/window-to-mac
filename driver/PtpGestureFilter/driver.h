#pragma once

#include <ntddk.h>
#include <wdf.h>

#include "gesture/driver_protocol.hpp"

typedef struct _PTPG_DEVICE_CONTEXT {
    WDFDEVICE Device;
    BOOLEAN Armed;
    UINT64 SessionId;
    UINT64 PolicyVersion;
    LARGE_INTEGER LastHeartbeat;
    LONGLONG LastHeartbeatQpc;
    LARGE_INTEGER QpcFrequency;
    KSPIN_LOCK FrameLock;
    gesture::driver_protocol::FramePacket LatestFrame;
    WDFREQUEST PendingFrameRequest;
    WDFTIMER HeartbeatTimer;
    BOOLEAN LatestFrameValid;
    BOOLEAN SessionActive;
    BOOLEAN Draining;
    ULONG ObservedInputReports;
    ULONG LastInputReportBytes;
    ULONG FourFingerSessions;
    ULONG ObservedInternalControls;
    ULONG ObservedBulkTransfers;
    ULONG LastInternalIoControl;
    ULONG ObservedDefaultRequests;
    UCHAR LastDefaultMajorFunction;
    UCHAR LastContactCount;
    NTSTATUS LastInputStatus;
} PTPG_DEVICE_CONTEXT, *PPTPG_DEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(PTPG_DEVICE_CONTEXT, PtpGestureGetDeviceContext)

typedef struct _PTPG_DRIVER_CONTEXT {
    PPTPG_DEVICE_CONTEXT FilterContext;
    WDFDEVICE ControlDevice;
} PTPG_DRIVER_CONTEXT, *PPTPG_DRIVER_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(PTPG_DRIVER_CONTEXT, PtpGestureGetDriverContext)

extern "C" {

DRIVER_INITIALIZE DriverEntry;

EVT_WDF_DRIVER_DEVICE_ADD PtpGestureEvtDeviceAdd;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL PtpGestureEvtIoDeviceControl;
EVT_WDF_IO_QUEUE_IO_INTERNAL_DEVICE_CONTROL PtpGestureEvtIoInternalDeviceControl;
EVT_WDF_IO_QUEUE_IO_DEFAULT PtpGestureEvtIoDefault;
EVT_WDF_REQUEST_COMPLETION_ROUTINE PtpGestureInternalCompletion;
EVT_WDF_OBJECT_CONTEXT_CLEANUP PtpGestureEvtCleanup;
EVT_WDF_TIMER PtpGestureEvtHeartbeatTimer;

}

