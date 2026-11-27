#include "driver.h"

#include "gesture/ptp/synaptics_report.hpp"

#include <wdmsec.h>
#include <usb.h>

#ifdef ALLOC_PRAGMA
#pragma alloc_text(INIT, DriverEntry)
#pragma alloc_text(PAGE, PtpGestureEvtDeviceAdd)
#endif

namespace {

constexpr ULONG kDriverBuild = 7;
constexpr ULONG kPanelWidthMicrometres = 117000;
constexpr ULONG kPanelHeightMicrometres = 72000;
constexpr LONGLONG kHeartbeatTimeout100ns = 10'000'000;

void RecordDeviceAddStage(ULONG stage, NTSTATUS status) noexcept {
    UNICODE_STRING keyName =
        RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\PtpGestureFilter");
    OBJECT_ATTRIBUTES attributes;
    InitializeObjectAttributes(
        &attributes,
        &keyName,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
        nullptr,
        nullptr);

    HANDLE key = nullptr;
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        return;
    }

    UNICODE_STRING stageName = RTL_CONSTANT_STRING(L"AddStage");
    UNICODE_STRING statusName = RTL_CONSTANT_STRING(L"AddStatus");
    const auto statusValue = static_cast<ULONG>(status);
    ZwSetValueKey(
        key,
        &stageName,
        0,
        REG_DWORD,
        const_cast<ULONG*>(&stage),
        sizeof(stage));
    ZwSetValueKey(
        key,
        &statusName,
        0,
        REG_DWORD,
        const_cast<ULONG*>(&statusValue),
        sizeof(statusValue));
    ZwClose(key);
}

bool IsValidHeader(
    gesture::driver_protocol::PtpUInt32 magic,
    gesture::driver_protocol::PtpUInt16 version,
    gesture::driver_protocol::PtpUInt16 structureSize,
    gesture::driver_protocol::PtpUInt16 expectedSize) noexcept {

    return magic == gesture::driver_protocol::kProtocolMagic &&
        version == gesture::driver_protocol::kProtocolVersion &&
        structureSize == expectedSize;
}

void ForwardRequest(WDFREQUEST request, WDFDEVICE device) noexcept {
    WdfRequestFormatRequestUsingCurrentType(request);
    if (!WdfRequestSend(
            request,
            WdfDeviceGetIoTarget(device),
            WDF_NO_SEND_OPTIONS)) {
        WdfRequestComplete(request, WdfRequestGetStatus(request));
    }
}

void CompleteInputRequest(
    WDFREQUEST request,
    size_t inputLength,
    size_t expectedLength,
    void** buffer) noexcept {

    if (inputLength < expectedLength) {
        WdfRequestComplete(request, STATUS_BUFFER_TOO_SMALL);
        return;
    }
    size_t actualLength = 0;
    if (!NT_SUCCESS(WdfRequestRetrieveInputBuffer(
            request,
            expectedLength,
            buffer,
            &actualLength)) ||
        actualLength < expectedLength) {
        WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
    }
}

gesture::driver_protocol::FramePacket BuildFramePacket(
    const gesture::ptp::SynapticsFrame& decoded,
    UINT32 sequence,
    gesture::driver_protocol::SessionFlags sessionFlags) noexcept {

    gesture::driver_protocol::FramePacket frame{};
    frame.sequence = sequence;
    frame.qpcTimestamp = 0;
    frame.scanTicks = decoded.scanTime;
    frame.sessionFlags = sessionFlags;
    frame.reportId = gesture::ptp::kSynapticsPtpReportId;
    frame.contactCount = decoded.reportedContactCount;

    for (UCHAR index = 0; index < decoded.reportedContactCount; ++index) {
        auto& contact = frame.contacts[index];
        const auto& decodedContact = decoded.contacts[index];
        contact.contactId = decodedContact.id;
        contact.flags = gesture::driver_protocol::ContactFlags::None;
        if (decodedContact.tip) {
            contact.flags = contact.flags |
                gesture::driver_protocol::ContactFlags::Tip;
        }
        if (decodedContact.confidence) {
            contact.flags = contact.flags |
                gesture::driver_protocol::ContactFlags::Confidence;
        }

        const auto x = static_cast<ULONG>(decodedContact.rawX);
        const auto y = static_cast<ULONG>(decodedContact.rawY);
        contact.xMicrometres = static_cast<INT32>(
            (static_cast<ULONGLONG>(x) * kPanelWidthMicrometres) / 1404U);
        contact.yMicrometres = static_cast<INT32>(
            (static_cast<ULONGLONG>(y) * kPanelHeightMicrometres) / 864U);
    }
    return frame;
}

void PublishFrame(
    PPTPG_DEVICE_CONTEXT context,
    const gesture::driver_protocol::FramePacket& frame) noexcept {

    KIRQL oldIrql;
    KeAcquireSpinLock(&context->FrameLock, &oldIrql);
    context->LatestFrame = frame;
    context->LatestFrameValid = TRUE;
    auto pending = context->PendingFrameRequest;
    context->PendingFrameRequest = nullptr;
    KeReleaseSpinLock(&context->FrameLock, oldIrql);

    if (!pending) {
        return;
    }

    void* output = nullptr;
    const auto status = WdfRequestRetrieveOutputBuffer(
        pending,
        sizeof(frame),
        &output,
        nullptr);
    if (NT_SUCCESS(status)) {
        RtlCopyMemory(output, &frame, sizeof(frame));
        WdfRequestCompleteWithInformation(pending, STATUS_SUCCESS, sizeof(frame));
    } else {
        WdfRequestComplete(pending, status);
    }
}

void ProcessPtpReport(
    PPTPG_DEVICE_CONTEXT context,
    UCHAR* report,
    ULONG reportLength) noexcept {

    gesture::ptp::SynapticsFrame decoded{};
    if (!gesture::ptp::decodeSynapticsPtpReport(report, reportLength, decoded)) {
        return;
    }

    const auto activeCount = decoded.activeContactCount;

    KIRQL oldIrql;
    KeAcquireSpinLock(&context->FrameLock, &oldIrql);
    context->LastContactCount = activeCount;

    if (context->Draining) {
        if (activeCount == 0) {
            context->Draining = FALSE;
        } else {
            gesture::ptp::suppressSynapticsPtpContacts(report, reportLength);
        }
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        return;
    }

    if (!context->Armed) {
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        return;
    }

    if (!context->SessionActive && activeCount >= 4) {
        context->SessionActive = TRUE;
        ++context->FourFingerSessions;
    }

    if (!context->SessionActive) {
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        return;
    }

    auto frame = BuildFramePacket(
        decoded,
        context->ObservedInputReports,
        activeCount == 0
            ? gesture::driver_protocol::SessionFlags::Draining
            : gesture::driver_protocol::SessionFlags::Owned);
    frame.qpcTimestamp = static_cast<UINT64>(
        KeQueryPerformanceCounter(&context->QpcFrequency).QuadPart);
    if (activeCount == 0) {
        context->SessionActive = FALSE;
    }

    gesture::ptp::suppressSynapticsPtpContacts(report, reportLength);
    KeReleaseSpinLock(&context->FrameLock, oldIrql);

    PublishFrame(context, frame);
}

} // namespace

extern "C" NTSTATUS DriverEntry(
    PDRIVER_OBJECT driverObject,
    PUNICODE_STRING registryPath) {

    WDF_DRIVER_CONFIG config;
    WDF_DRIVER_CONFIG_INIT(&config, PtpGestureEvtDeviceAdd);

    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, PTPG_DRIVER_CONTEXT);

    WDFDRIVER driver = nullptr;
    const auto status = WdfDriverCreate(
        driverObject,
        registryPath,
        &attributes,
        &config,
        &driver);
    if (!NT_SUCCESS(status)) {
        KdPrint(("PtpGestureFilter: WdfDriverCreate failed 0x%08X\n", status));
    }
    return status;
}

extern "C" NTSTATUS PtpGestureEvtDeviceAdd(
    WDFDRIVER driver,
    PWDFDEVICE_INIT deviceInit) {

    UNREFERENCED_PARAMETER(driver);
    PAGED_CODE();

    RecordDeviceAddStage(1, STATUS_SUCCESS);

    WdfFdoInitSetFilter(deviceInit);

    RecordDeviceAddStage(2, STATUS_SUCCESS);

    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, PTPG_DEVICE_CONTEXT);
    attributes.EvtCleanupCallback = PtpGestureEvtCleanup;

    WDFDEVICE device = nullptr;
    auto status = WdfDeviceCreate(&deviceInit, &attributes, &device);
    RecordDeviceAddStage(3, status);
    if (!NT_SUCCESS(status)) {
        KdPrint(("PtpGestureFilter: WdfDeviceCreate failed 0x%08X\n", status));
        return status;
    }

#ifdef PTPG_MINIMAL_DRIVER
    return STATUS_SUCCESS;
#else
    auto* context = PtpGestureGetDeviceContext(device);
    context->Device = device;
    context->LastHeartbeat.QuadPart = 0;
    context->LastInputStatus = STATUS_PENDING;
    KeInitializeSpinLock(&context->FrameLock);
    context->LastHeartbeatQpc =
        KeQueryPerformanceCounter(&context->QpcFrequency).QuadPart;

    auto* driverContext = PtpGestureGetDriverContext(WdfDeviceGetDriver(device));
    driverContext->FilterContext = context;

    WDF_IO_QUEUE_CONFIG filterQueueConfig;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(
        &filterQueueConfig,
        WdfIoQueueDispatchParallel);
    filterQueueConfig.EvtIoInternalDeviceControl = PtpGestureEvtIoInternalDeviceControl;
    filterQueueConfig.EvtIoDefault = PtpGestureEvtIoDefault;

    status = WdfIoQueueCreate(
        device,
        &filterQueueConfig,
        WDF_NO_OBJECT_ATTRIBUTES,
        WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) {
        RecordDeviceAddStage(4, status);
        KdPrint(("PtpGestureFilter: WdfIoQueueCreate failed 0x%08X\n", status));
        return status;
    }
    RecordDeviceAddStage(4, STATUS_SUCCESS);

    if (!driverContext->ControlDevice) {
        DECLARE_CONST_UNICODE_STRING(
            controlSddl,
            L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;AU)");
        auto controlInit = WdfControlDeviceInitAllocate(
            WdfDeviceGetDriver(device),
            &controlSddl);
        if (!controlInit) {
            RecordDeviceAddStage(5, STATUS_INSUFFICIENT_RESOURCES);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RecordDeviceAddStage(5, STATUS_SUCCESS);

        DECLARE_CONST_UNICODE_STRING(
            controlDeviceName,
            L"\\Device\\PtpGestureFilterControl");
        status = WdfDeviceInitAssignName(controlInit, &controlDeviceName);
        if (!NT_SUCCESS(status)) {
            WdfDeviceInitFree(controlInit);
            RecordDeviceAddStage(6, status);
            return status;
        }

        WdfDeviceInitSetDeviceType(controlInit, FILE_DEVICE_UNKNOWN);
        WdfDeviceInitSetCharacteristics(
            controlInit,
            FILE_DEVICE_SECURE_OPEN,
            FALSE);
        WdfDeviceInitSetIoType(controlInit, WdfDeviceIoBuffered);

        status = WdfDeviceCreate(
            &controlInit,
            WDF_NO_OBJECT_ATTRIBUTES,
            &driverContext->ControlDevice);
        if (!NT_SUCCESS(status)) {
            RecordDeviceAddStage(6, status);
            KdPrint(("PtpGestureFilter: Control WdfDeviceCreate failed 0x%08X\n", status));
            return status;
        }
        RecordDeviceAddStage(6, STATUS_SUCCESS);

        DECLARE_CONST_UNICODE_STRING(
            controlSymbolicLink,
            L"\\DosDevices\\PtpGestureFilterControl");
        status = WdfDeviceCreateSymbolicLink(
            driverContext->ControlDevice,
            &controlSymbolicLink);
        if (!NT_SUCCESS(status)) {
            RecordDeviceAddStage(7, status);
            KdPrint(("PtpGestureFilter: CreateSymbolicLink failed 0x%08X\n", status));
            return status;
        }
        RecordDeviceAddStage(7, STATUS_SUCCESS);

        WDF_IO_QUEUE_CONFIG controlQueueConfig;
        WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(
            &controlQueueConfig,
            WdfIoQueueDispatchParallel);
        controlQueueConfig.EvtIoDeviceControl = PtpGestureEvtIoDeviceControl;
        status = WdfIoQueueCreate(
            driverContext->ControlDevice,
            &controlQueueConfig,
            WDF_NO_OBJECT_ATTRIBUTES,
            WDF_NO_HANDLE);
        if (!NT_SUCCESS(status)) {
            RecordDeviceAddStage(8, status);
            KdPrint(("PtpGestureFilter: Control WdfIoQueueCreate failed 0x%08X\n", status));
            return status;
        }
        RecordDeviceAddStage(8, STATUS_SUCCESS);
        WdfControlFinishInitializing(driverContext->ControlDevice);
        RecordDeviceAddStage(9, STATUS_SUCCESS);
    }

    WDF_TIMER_CONFIG timerConfig;
    WDF_TIMER_CONFIG_INIT_PERIODIC(
        &timerConfig,
        PtpGestureEvtHeartbeatTimer,
        100);
    WDF_OBJECT_ATTRIBUTES timerAttributes;
    WDF_OBJECT_ATTRIBUTES_INIT(&timerAttributes);
    timerAttributes.ParentObject = device;
    status = WdfTimerCreate(
        &timerConfig,
        &timerAttributes,
        &context->HeartbeatTimer);
    if (!NT_SUCCESS(status)) {
        RecordDeviceAddStage(10, status);
        KdPrint(("PtpGestureFilter: WdfTimerCreate failed 0x%08X\n", status));
        return status;
    }
    RecordDeviceAddStage(10, STATUS_SUCCESS);
    WdfTimerStart(context->HeartbeatTimer, WDF_REL_TIMEOUT_IN_MS(100));

    KdPrint(("PtpGestureFilter: attached in pass-through mode\n"));
    RecordDeviceAddStage(11, STATUS_SUCCESS);
    return STATUS_SUCCESS;
#endif
}

extern "C" VOID PtpGestureEvtCleanup(WDFOBJECT object) {
    const auto device = static_cast<WDFDEVICE>(object);
    auto* context = PtpGestureGetDeviceContext(device);
    auto* driverContext = PtpGestureGetDriverContext(WdfDeviceGetDriver(device));
    driverContext->FilterContext = nullptr;

    KIRQL oldIrql;
    KeAcquireSpinLock(&context->FrameLock, &oldIrql);
    auto pending = context->PendingFrameRequest;
    context->PendingFrameRequest = nullptr;
    context->LatestFrameValid = FALSE;
    KeReleaseSpinLock(&context->FrameLock, oldIrql);

    if (pending) {
        WdfRequestComplete(pending, STATUS_CANCELLED);
    }
}

extern "C" VOID PtpGestureEvtHeartbeatTimer(WDFTIMER timer) {
    const auto device = WdfTimerGetParentObject(timer);
    auto* context = PtpGestureGetDeviceContext(
        static_cast<WDFDEVICE>(device));
    LARGE_INTEGER frequency{};
    const auto now = KeQueryPerformanceCounter(&frequency).QuadPart;

    KIRQL oldIrql;
    KeAcquireSpinLock(&context->FrameLock, &oldIrql);
    if (context->Armed &&
        frequency.QuadPart > 0 &&
        now - context->LastHeartbeatQpc >
            kHeartbeatTimeout100ns * frequency.QuadPart / 10'000'000LL) {
        context->Armed = FALSE;
        context->Draining = context->SessionActive;
        context->SessionId = 0;
        context->PolicyVersion = 0;
    }
    KeReleaseSpinLock(&context->FrameLock, oldIrql);
}

extern "C" VOID PtpGestureEvtIoDefault(
    WDFQUEUE queue,
    WDFREQUEST request) {

    auto* driverContext = PtpGestureGetDriverContext(
        WdfDeviceGetDriver(WdfIoQueueGetDevice(queue)));
    auto* context = driverContext->FilterContext;
    const auto irp = WdfRequestWdmGetIrp(request);
    const auto majorFunction = irp
        ? IoGetCurrentIrpStackLocation(irp)->MajorFunction
        : UCHAR{0};

    if (context) {
        KIRQL oldIrql;
        KeAcquireSpinLock(&context->FrameLock, &oldIrql);
        ++context->ObservedDefaultRequests;
        context->LastDefaultMajorFunction = majorFunction;
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
    }

    ForwardRequest(request, WdfIoQueueGetDevice(queue));
}

extern "C" VOID PtpGestureEvtIoInternalDeviceControl(
    WDFQUEUE queue,
    WDFREQUEST request,
    size_t outputBufferLength,
    size_t inputBufferLength,
    ULONG ioControlCode) {

    UNREFERENCED_PARAMETER(outputBufferLength);
    UNREFERENCED_PARAMETER(inputBufferLength);
    auto* driverContext = PtpGestureGetDriverContext(
        WdfDeviceGetDriver(WdfIoQueueGetDevice(queue)));
    auto* context = driverContext->FilterContext;
    if (!context) {
        WdfRequestComplete(request, STATUS_DEVICE_NOT_READY);
        return;
    }
    KIRQL oldIrql;
    KeAcquireSpinLock(&context->FrameLock, &oldIrql);
    ++context->ObservedInternalControls;
    context->LastInternalIoControl = ioControlCode;
    KeReleaseSpinLock(&context->FrameLock, oldIrql);

    WdfRequestFormatRequestUsingCurrentType(request);
    WdfRequestSetCompletionRoutine(
        request,
        PtpGestureInternalCompletion,
        context);
    if (!WdfRequestSend(
            request,
            WdfDeviceGetIoTarget(context->Device),
            WDF_NO_SEND_OPTIONS)) {
        WdfRequestComplete(request, WdfRequestGetStatus(request));
    }
}

extern "C" VOID PtpGestureInternalCompletion(
    WDFREQUEST request,
    WDFIOTARGET target,
    PWDF_REQUEST_COMPLETION_PARAMS completionParams,
    WDFCONTEXT completionContext) {

    UNREFERENCED_PARAMETER(target);

    auto* context = static_cast<PPTPG_DEVICE_CONTEXT>(completionContext);
    KIRQL oldIrql;
    KeAcquireSpinLock(&context->FrameLock, &oldIrql);
    context->LastInputStatus = completionParams->IoStatus.Status;
    KeReleaseSpinLock(&context->FrameLock, oldIrql);

    const auto irp = WdfRequestWdmGetIrp(request);
    if (irp) {
        const auto stack = IoGetCurrentIrpStackLocation(irp);
        const auto urb = static_cast<PURB>(stack->Parameters.Others.Argument1);
        if (urb &&
            urb->UrbHeader.Function == URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER &&
            NT_SUCCESS(completionParams->IoStatus.Status)) {
            KeAcquireSpinLock(&context->FrameLock, &oldIrql);
            ++context->ObservedInputReports;
            ++context->ObservedBulkTransfers;
            context->LastInputReportBytes =
                urb->UrbBulkOrInterruptTransfer.TransferBufferLength;
            KeReleaseSpinLock(&context->FrameLock, oldIrql);

            ProcessPtpReport(
                context,
                static_cast<UCHAR*>(urb->UrbBulkOrInterruptTransfer.TransferBuffer),
                urb->UrbBulkOrInterruptTransfer.TransferBufferLength);
        } else {
            void* output = nullptr;
            size_t outputLength = 0;
            const auto retrieveStatus = WdfRequestRetrieveOutputBuffer(
                request,
                2,
                &output,
                &outputLength);
            if (NT_SUCCESS(retrieveStatus) && output) {
                KeAcquireSpinLock(&context->FrameLock, &oldIrql);
                context->LastInputReportBytes = static_cast<ULONG>(outputLength);
                KeReleaseSpinLock(&context->FrameLock, oldIrql);

                ProcessPtpReport(
                    context,
                    static_cast<UCHAR*>(output),
                    static_cast<ULONG>(outputLength));
            }
        }
    }

    WdfRequestComplete(request, completionParams->IoStatus.Status);
}

extern "C" VOID PtpGestureEvtIoDeviceControl(
    WDFQUEUE queue,
    WDFREQUEST request,
    size_t outputBufferLength,
    size_t inputBufferLength,
    ULONG ioControlCode) {

    auto* driverContext = PtpGestureGetDriverContext(
        WdfDeviceGetDriver(WdfIoQueueGetDevice(queue)));
    auto* context = driverContext->FilterContext;
    if (!context) {
        WdfRequestComplete(request, STATUS_DEVICE_NOT_READY);
        return;
    }
    size_t information = 0;

    switch (ioControlCode) {
    case gesture::driver_protocol::IOCTL_PTPG_GET_CAPABILITIES: {
        if (outputBufferLength < sizeof(gesture::driver_protocol::DeviceCapabilities)) {
            WdfRequestComplete(request, STATUS_BUFFER_TOO_SMALL);
            return;
        }
        void* output = nullptr;
        if (!NT_SUCCESS(WdfRequestRetrieveOutputBuffer(
                request,
                sizeof(gesture::driver_protocol::DeviceCapabilities),
                &output,
                nullptr))) {
            WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
            return;
        }

        gesture::driver_protocol::DeviceCapabilities capabilities{};
        capabilities.flags = gesture::driver_protocol::CapabilityFlags::PrecisionTouchpad;
        if (context->Armed) {
            capabilities.flags = capabilities.flags |
                gesture::driver_protocol::CapabilityFlags::CustomizationArmed;
        }
        capabilities.maxContacts = 5;
        capabilities.driverBuild = kDriverBuild;
        RtlCopyMemory(output, &capabilities, sizeof(capabilities));
        information = sizeof(capabilities);
        WdfRequestCompleteWithInformation(request, STATUS_SUCCESS, information);
        return;
    }

    case gesture::driver_protocol::IOCTL_PTPG_ARM: {
        void* input = nullptr;
        CompleteInputRequest(
            request,
            inputBufferLength,
            sizeof(gesture::driver_protocol::ArmRequest),
            &input);
        if (!input) {
            return;
        }
        const auto* arm = static_cast<const gesture::driver_protocol::ArmRequest*>(input);
        if (!IsValidHeader(
                arm->magic,
                arm->version,
                arm->structureSize,
                sizeof(*arm))) {
            WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
            return;
        }
        KIRQL oldIrql;
        KeAcquireSpinLock(&context->FrameLock, &oldIrql);
        context->Armed = TRUE;
        context->Draining = FALSE;
        context->SessionId = arm->sessionId;
        context->PolicyVersion = arm->policyVersion;
        context->LastHeartbeatQpc =
            KeQueryPerformanceCounter(&context->QpcFrequency).QuadPart;
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        WdfRequestComplete(request, STATUS_SUCCESS);
        return;
    }

    case gesture::driver_protocol::IOCTL_PTPG_DISARM: {
        void* input = nullptr;
        CompleteInputRequest(
            request,
            inputBufferLength,
            sizeof(gesture::driver_protocol::DisarmRequest),
            &input);
        if (!input) {
            return;
        }
        const auto* disarm = static_cast<const gesture::driver_protocol::DisarmRequest*>(input);
        if (!IsValidHeader(
                disarm->magic,
                disarm->version,
                disarm->structureSize,
                sizeof(*disarm))) {
            WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
            return;
        }
        KIRQL oldIrql;
        KeAcquireSpinLock(&context->FrameLock, &oldIrql);
        context->Armed = FALSE;
        context->Draining = context->SessionActive;
        context->SessionId = 0;
        context->PolicyVersion = 0;
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        WdfRequestComplete(request, STATUS_SUCCESS);
        return;
    }

    case gesture::driver_protocol::IOCTL_PTPG_HEARTBEAT: {
        void* input = nullptr;
        CompleteInputRequest(
            request,
            inputBufferLength,
            sizeof(gesture::driver_protocol::Heartbeat),
            &input);
        if (!input) {
            return;
        }
        const auto* heartbeat = static_cast<const gesture::driver_protocol::Heartbeat*>(input);
        if (!IsValidHeader(
                heartbeat->magic,
                heartbeat->version,
                heartbeat->structureSize,
                sizeof(*heartbeat))) {
            WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
            return;
        }
        KIRQL oldIrql;
        KeAcquireSpinLock(&context->FrameLock, &oldIrql);
        const auto sessionMatches =
            context->Armed &&
            heartbeat->sessionId == context->SessionId &&
            heartbeat->policyVersion == context->PolicyVersion;
        if (sessionMatches) {
            context->LastHeartbeatQpc =
                KeQueryPerformanceCounter(&context->QpcFrequency).QuadPart;
        }
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        if (!sessionMatches) {
            WdfRequestComplete(request, STATUS_INVALID_DEVICE_STATE);
            return;
        }
        WdfRequestComplete(request, STATUS_SUCCESS);
        return;
    }

    case gesture::driver_protocol::IOCTL_PTPG_CANCEL_SESSION: {
        void* input = nullptr;
        CompleteInputRequest(
            request,
            inputBufferLength,
            sizeof(gesture::driver_protocol::CancelSessionRequest),
            &input);
        if (!input) {
            return;
        }
        const auto* cancel =
            static_cast<const gesture::driver_protocol::CancelSessionRequest*>(input);
        if (!IsValidHeader(
                cancel->magic,
                cancel->version,
                cancel->structureSize,
                sizeof(*cancel))) {
            WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
            return;
        }
        KIRQL oldIrql;
        KeAcquireSpinLock(&context->FrameLock, &oldIrql);
        if (context->Armed && cancel->sessionId == context->SessionId) {
            context->Armed = FALSE;
            context->Draining = context->SessionActive;
            context->SessionId = 0;
            context->PolicyVersion = 0;
        }
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        WdfRequestComplete(request, STATUS_SUCCESS);
        return;
    }

    case gesture::driver_protocol::IOCTL_PTPG_GET_DIAGNOSTICS: {
        if (outputBufferLength < sizeof(gesture::driver_protocol::DriverDiagnostics)) {
            WdfRequestComplete(request, STATUS_BUFFER_TOO_SMALL);
            return;
        }
        void* output = nullptr;
        if (!NT_SUCCESS(WdfRequestRetrieveOutputBuffer(
                request,
                sizeof(gesture::driver_protocol::DriverDiagnostics),
                &output,
                nullptr))) {
            WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
            return;
        }
        gesture::driver_protocol::DriverDiagnostics diagnostics{};
        KIRQL oldIrql;
        KeAcquireSpinLock(&context->FrameLock, &oldIrql);
        diagnostics.observedInputReports = context->ObservedInputReports;
        diagnostics.lastInputReportBytes = context->LastInputReportBytes;
        diagnostics.lastInputStatus =
            static_cast<gesture::driver_protocol::PtpUInt32>(context->LastInputStatus);
        diagnostics.fourFingerSessions = context->FourFingerSessions;
        diagnostics.lastContactCount = context->LastContactCount;
        diagnostics.observedInternalControls = context->ObservedInternalControls;
        diagnostics.observedBulkTransfers = context->ObservedBulkTransfers;
        diagnostics.lastInternalIoControl = context->LastInternalIoControl;
        diagnostics.observedDefaultRequests = context->ObservedDefaultRequests;
        diagnostics.lastDefaultMajorFunction = context->LastDefaultMajorFunction;
        diagnostics.armedSessionId = context->SessionId;
        diagnostics.policyVersion = context->PolicyVersion;
        diagnostics.armed = context->Armed ? 1 : 0;
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        RtlCopyMemory(output, &diagnostics, sizeof(diagnostics));
        information = sizeof(diagnostics);
        WdfRequestCompleteWithInformation(request, STATUS_SUCCESS, information);
        return;
    }

    case gesture::driver_protocol::IOCTL_PTPG_READ_FRAME: {
        if (outputBufferLength < sizeof(gesture::driver_protocol::FramePacket)) {
            WdfRequestComplete(request, STATUS_BUFFER_TOO_SMALL);
            return;
        }
        void* output = nullptr;
        if (!NT_SUCCESS(WdfRequestRetrieveOutputBuffer(
                request,
                sizeof(gesture::driver_protocol::FramePacket),
                &output,
                nullptr))) {
            WdfRequestComplete(request, STATUS_INVALID_PARAMETER);
            return;
        }

        KIRQL oldIrql;
        KeAcquireSpinLock(&context->FrameLock, &oldIrql);
        if (context->LatestFrameValid) {
            RtlCopyMemory(
                output,
                &context->LatestFrame,
                sizeof(gesture::driver_protocol::FramePacket));
            context->LatestFrameValid = FALSE;
            KeReleaseSpinLock(&context->FrameLock, oldIrql);
            WdfRequestCompleteWithInformation(
                request,
                STATUS_SUCCESS,
                sizeof(gesture::driver_protocol::FramePacket));
            return;
        }
        auto previous = context->PendingFrameRequest;
        context->PendingFrameRequest = request;
        KeReleaseSpinLock(&context->FrameLock, oldIrql);
        if (previous) {
            WdfRequestComplete(previous, STATUS_CANCELLED);
        }
        return;
    }

    default:
        ForwardRequest(request, context->Device);
        return;
    }
}

