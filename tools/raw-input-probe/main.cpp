#include "gesture/ptp/synaptics_report.hpp"

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr wchar_t kWindowClassName[] = L"GestureRawInputProbeWindow";
constexpr int kRunSeconds = 60;

std::string hexBytes(const BYTE* data, DWORD length) {
    std::ostringstream stream;
    stream << std::hex << std::setfill('0');
    for (DWORD index = 0; index < length && index < 16; ++index) {
        stream << ' ' << std::setw(2) << static_cast<unsigned>(data[index]);
    }
    return stream.str();
}

void printFrame(const gesture::ptp::SynapticsFrame& frame) {
    std::printf(
        "contacts=%u active=%u scan=%u",
        static_cast<unsigned>(frame.reportedContactCount),
        static_cast<unsigned>(frame.activeContactCount),
        static_cast<unsigned>(frame.scanTime));
    for (int index = 0; index < 5; ++index) {
        const auto& contact = frame.contacts[index];
        if (!contact.tip) {
            continue;
        }
        std::printf(
            " [%u:%u,%u]",
            static_cast<unsigned>(contact.id),
            static_cast<unsigned>(contact.rawX),
            static_cast<unsigned>(contact.rawY));
    }
    std::printf("\n");
    std::fflush(stdout);
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message != WM_INPUT) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    UINT size = 0;
    if (GetRawInputData(
            reinterpret_cast<HRAWINPUT>(lParam),
            RID_INPUT,
            nullptr,
            &size,
            sizeof(RAWINPUTHEADER)) == UINT_MAX) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    std::vector<BYTE> buffer(size);
    if (GetRawInputData(
            reinterpret_cast<HRAWINPUT>(lParam),
            RID_INPUT,
            buffer.data(),
            &size,
            sizeof(RAWINPUTHEADER)) != size) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    const auto* raw = reinterpret_cast<const RAWINPUT*>(buffer.data());
    if (raw->header.dwType != RIM_TYPEHID) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    const auto* report = raw->data.hid.bRawData;
    const auto reportLength = raw->data.hid.dwSizeHid;
    gesture::ptp::SynapticsFrame frame{};
    if (gesture::ptp::decodeSynapticsPtpReport(report, reportLength, frame)) {
        printFrame(frame);
    } else if (reportLength > 0) {
        std::printf(
            "raw hid report (%u bytes):%s\n",
            static_cast<unsigned>(reportLength),
            hexBytes(report, reportLength).c_str());
        std::fflush(stdout);
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int listRawInputDevices() {
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) == UINT_MAX) {
        std::fprintf(stderr, "GetRawInputDeviceList size failed\n");
        return 1;
    }

    std::vector<RAWINPUTDEVICELIST> devices(count);
    if (GetRawInputDeviceList(
            devices.data(),
            &count,
            sizeof(RAWINPUTDEVICELIST)) == UINT_MAX) {
        std::fprintf(stderr, "GetRawInputDeviceList failed\n");
        return 1;
    }

    for (const auto& device : devices) {
        if (device.dwType != RIM_TYPEHID) {
            continue;
        }
        RID_DEVICE_INFO info{};
        UINT size = sizeof(info);
        info.cbSize = size;
        if (GetRawInputDeviceInfoW(
                device.hDevice,
                RIDI_DEVICEINFO,
                &info,
                &size) != size) {
            continue;
        }
        std::printf(
            "hid usagePage=0x%04X usage=0x%04X vendor=0x%04X product=0x%04X\n",
            static_cast<unsigned>(info.hid.usUsagePage),
            static_cast<unsigned>(info.hid.usUsage),
            static_cast<unsigned>(info.hid.dwVendorId),
            static_cast<unsigned>(info.hid.dwProductId));
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--list") {
        return listRawInputDevices();
    }
    auto runSeconds = kRunSeconds;
    auto showWindow = false;
    for (int index = 1; index < argc; ++index) {
        const auto argument = std::string_view(argv[index]);
        if (argument == "--seconds" && index + 1 < argc) {
            runSeconds = std::max(1, std::stoi(argv[++index]));
        } else if (argument == "--show") {
            showWindow = true;
        }
    }

    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = kWindowClassName;
    if (!RegisterClassExW(&windowClass)) {
        std::fprintf(stderr, "RegisterClassEx failed: %lu\n", GetLastError());
        return 1;
    }

    HWND window = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        kWindowClassName,
        L"Gesture Raw Input Probe",
        WS_OVERLAPPEDWINDOW,
        0,
        0,
        0,
        0,
        nullptr,
        nullptr,
        instance,
        nullptr);
    if (!window) {
        std::fprintf(stderr, "CreateWindowEx failed: %lu\n", GetLastError());
        return 1;
    }
    if (showWindow) {
        SetWindowPos(
            window,
            HWND_TOP,
            40,
            40,
            320,
            140,
            SWP_SHOWWINDOW | SWP_NOACTIVATE);
        UpdateWindow(window);
    }

    RAWINPUTDEVICE device{};
    device.usUsagePage = 0x0D;
    device.usUsage = 0x05;
    device.dwFlags = RIDEV_INPUTSINK;
    device.hwndTarget = window;
    if (!RegisterRawInputDevices(&device, 1, sizeof(device))) {
        std::fprintf(stderr, "RegisterRawInputDevices failed: %lu\n", GetLastError());
        return 1;
    }

    std::printf(
        "listening for Precision Touchpad raw input for %d seconds...\n",
        runSeconds);
    std::fflush(stdout);

    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::seconds(runSeconds);
    auto lastHeartbeat = std::chrono::steady_clock::now();
    MSG message{};
    while (std::chrono::steady_clock::now() < deadline) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        const auto waitResult = MsgWaitForMultipleObjects(
            0,
            nullptr,
            FALSE,
            static_cast<DWORD>(
                std::max<std::int64_t>(0, remaining.count())),
            QS_ALLINPUT);
        if (waitResult == WAIT_TIMEOUT) {
            break;
        }
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        if (std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - lastHeartbeat) >=
            std::chrono::seconds(10)) {
            std::printf("still listening...\n");
            std::fflush(stdout);
            lastHeartbeat = std::chrono::steady_clock::now();
        }
    }

    std::printf("probe finished\n");
    return 0;
}
