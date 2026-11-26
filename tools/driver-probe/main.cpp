#include "gesture/driver_protocol.hpp"

#include <Windows.h>
#include <setupapi.h>

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace {

struct FileHandleCloser {
    void operator()(HANDLE handle) const noexcept {
        if (handle != INVALID_HANDLE_VALUE && handle != nullptr) {
            CloseHandle(handle);
        }
    }
};

using UniqueHandle = std::unique_ptr<void, FileHandleCloser>;

std::optional<std::wstring> firstInterfacePath() {
    HDEVINFO devices = SetupDiGetClassDevsW(
        &gesture::driver_protocol::GUID_DEVINTERFACE_PTP_GESTURE,
        nullptr,
        nullptr,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }

    SP_DEVICE_INTERFACE_DATA interfaceData{};
    interfaceData.cbSize = sizeof(interfaceData);
    if (!SetupDiEnumDeviceInterfaces(
            devices,
            nullptr,
            &gesture::driver_protocol::GUID_DEVINTERFACE_PTP_GESTURE,
            0,
            &interfaceData)) {
        SetupDiDestroyDeviceInfoList(devices);
        return std::nullopt;
    }

    DWORD required = 0;
    SetupDiGetDeviceInterfaceDetailW(
        devices,
        &interfaceData,
        nullptr,
        0,
        &required,
        nullptr);

    auto detail = std::make_unique<BYTE[]>(required);
    auto* detailData = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail.get());
    detailData->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
    std::optional<std::wstring> path;
    if (SetupDiGetDeviceInterfaceDetailW(
            devices,
            &interfaceData,
            detailData,
            required,
            nullptr,
            nullptr)) {
        path = detailData->DevicePath;
    }

    SetupDiDestroyDeviceInfoList(devices);
    return path;
}

template <typename T>
T ioctl(HANDLE device, DWORD code, std::span<const BYTE> input = {}) {
    T output{};
    DWORD returned = 0;
    if (!DeviceIoControl(
            device,
            code,
            input.empty() ? nullptr : const_cast<BYTE*>(input.data()),
            static_cast<DWORD>(input.size()),
            &output,
            sizeof(output),
            &returned,
            nullptr)) {
        throw std::system_error(
            static_cast<int>(GetLastError()),
            std::system_category(),
            "DeviceIoControl");
    }
    if (returned != sizeof(output)) {
        throw std::runtime_error("unexpected IOCTL response size");
    }
    return output;
}

template <typename T, typename Request>
T ioctlInput(HANDLE device, DWORD code, const Request& request) {
    return ioctl<T>(
        device,
        code,
        std::span<const BYTE>(
            reinterpret_cast<const BYTE*>(&request),
            sizeof(request)));
}

template <typename Request>
void ioctlVoidInput(HANDLE device, DWORD code, const Request& request) {
    DWORD returned = 0;
    if (!DeviceIoControl(
            device,
            code,
            const_cast<Request*>(&request),
            sizeof(request),
            nullptr,
            0,
            &returned,
            nullptr)) {
        throw std::system_error(
            static_cast<int>(GetLastError()),
            std::system_category(),
            "DeviceIoControl");
    }
}

} // namespace

int main(int argc, char** argv) {
    const auto path = firstInterfacePath();
    if (!path) {
        std::cerr << "PTP gesture device interface not found. Is the driver installed?\n";
        return 1;
    }

    UniqueHandle device(CreateFileW(
        path->c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (device.get() == INVALID_HANDLE_VALUE) {
        std::cerr << "CreateFile failed: " << GetLastError() << '\n';
        return 2;
    }

    try {
        const auto capabilities = ioctl<gesture::driver_protocol::DeviceCapabilities>(
            device.get(),
            gesture::driver_protocol::IOCTL_PTPG_GET_CAPABILITIES);
        std::cout
            << "capabilities: version=" << capabilities.version
            << " build=" << capabilities.driverBuild
            << " maxContacts=" << static_cast<unsigned>(capabilities.maxContacts)
            << " flags=0x" << std::hex
            << static_cast<unsigned>(capabilities.flags) << std::dec << '\n';

        const auto diagnostics = ioctl<gesture::driver_protocol::DriverDiagnostics>(
            device.get(),
            gesture::driver_protocol::IOCTL_PTPG_GET_DIAGNOSTICS);
        std::cout
            << "diagnostics: observedReports=" << diagnostics.observedInputReports
            << " lastReportBytes=" << diagnostics.lastInputReportBytes
            << " lastStatus=0x" << std::hex << diagnostics.lastInputStatus
            << std::dec
            << " fourFingerSessions=" << diagnostics.fourFingerSessions
            << " lastContacts=" << diagnostics.lastContactCount
            << " internalControls=" << diagnostics.observedInternalControls
            << " bulkTransfers=" << diagnostics.observedBulkTransfers
            << " lastIoctl=0x" << std::hex
            << diagnostics.lastInternalIoControl << std::dec
            << " armed=" << static_cast<unsigned>(diagnostics.armed) << '\n';

        if (argc > 1 && std::string_view(argv[1]) == "--observe") {
            gesture::driver_protocol::ArmRequest arm{};
            arm.sessionId = 1;
            arm.policyVersion = 1;
            ioctlVoidInput(
                device.get(),
                gesture::driver_protocol::IOCTL_PTPG_ARM,
                arm);
            UniqueHandle heartbeatDevice(CreateFileW(
                path->c_str(),
                GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL,
                nullptr));
            if (heartbeatDevice.get() == INVALID_HANDLE_VALUE) {
                throw std::runtime_error("cannot open heartbeat handle");
            }
            std::cout << "armed; perform a four-finger touch or swipe now...\n" << std::flush;

            std::atomic<bool> stop{false};
            std::thread heartbeat([&] {
                while (!stop.load(std::memory_order_relaxed)) {
                    gesture::driver_protocol::Heartbeat beat{};
                    beat.sessionId = arm.sessionId;
                    beat.policyVersion = arm.policyVersion;
                    DWORD returned = 0;
                    DeviceIoControl(
                        heartbeatDevice.get(),
                        gesture::driver_protocol::IOCTL_PTPG_HEARTBEAT,
                        &beat,
                        sizeof(beat),
                        nullptr,
                        0,
                        &returned,
                        nullptr);
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
            });

            const auto frame = ioctl<gesture::driver_protocol::FramePacket>(
                device.get(),
                gesture::driver_protocol::IOCTL_PTPG_READ_FRAME);
            stop.store(true, std::memory_order_relaxed);
            heartbeat.join();

            std::cout
                << "frame: sequence=" << frame.sequence
                << " scan=" << frame.scanTicks
                << " contacts=" << static_cast<unsigned>(frame.contactCount)
                << " sessionFlags=0x" << std::hex
                << static_cast<unsigned>(frame.sessionFlags) << std::dec << '\n';
            for (unsigned i = 0; i < frame.contactCount; ++i) {
                const auto& contact = frame.contacts[i];
                std::cout
                    << "  contact[" << i << "] id=" << contact.contactId
                    << " flags=0x" << std::hex
                    << static_cast<unsigned>(contact.flags) << std::dec
                    << " xUm=" << contact.xMicrometres
                    << " yUm=" << contact.yMicrometres << '\n';
            }

            gesture::driver_protocol::DisarmRequest disarm{};
            disarm.sessionId = arm.sessionId;
            ioctlVoidInput(
                device.get(),
                gesture::driver_protocol::IOCTL_PTPG_DISARM,
                disarm);
        }
    } catch (const std::exception& error) {
        std::cerr << "IOCTL failed: " << error.what() << '\n';
        return 3;
    }

    return 0;
}

