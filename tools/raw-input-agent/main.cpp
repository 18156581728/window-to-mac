#include "gesture/gesture_detector.hpp"
#include "gesture/ptp/synaptics_report.hpp"
#include "gesture/types.hpp"

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr wchar_t kWindowClassName[] = L"GestureRawInputAgentWindow";
constexpr double kPanelWidthMm = 117.0;
constexpr double kPanelHeightMm = 72.0;
constexpr double kLogicalMaxX = 1404.0;
constexpr double kLogicalMaxY = 864.0;

struct AppState {
    gesture::GestureDetector detector;
    std::uint32_t sequence{};
    LARGE_INTEGER qpcFrequency{};
};

std::optional<std::ofstream> gLogStream;

void writeOutput(const std::string& line) {
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
    if (gLogStream && gLogStream->is_open()) {
        *gLogStream << line << '\n';
        gLogStream->flush();
    }
}

const char* commandName(gesture::GestureCommand command) {
    switch (command) {
    case gesture::GestureCommand::PreviousPage:
        return "PreviousPage";
    case gesture::GestureCommand::NextPage:
        return "NextPage";
    case gesture::GestureCommand::ShowOverview:
        return "ShowOverview";
    case gesture::GestureCommand::ShowAppExpose:
        return "ShowAppExpose";
    }
    return "Unknown";
}

const char* phaseName(gesture::GesturePhase phase) {
    switch (phase) {
    case gesture::GesturePhase::Idle:
        return "Idle";
    case gesture::GesturePhase::Candidate:
        return "Candidate";
    case gesture::GesturePhase::Tracking:
        return "Tracking";
    case gesture::GesturePhase::Completed:
        return "Completed";
    case gesture::GesturePhase::Cancelled:
        return "Cancelled";
    }
    return "Unknown";
}

std::int64_t timestampNs(LARGE_INTEGER counter, LARGE_INTEGER frequency) {
    if (frequency.QuadPart == 0) {
        return 0;
    }
    return static_cast<std::int64_t>(
        counter.QuadPart * 1'000'000'000LL / frequency.QuadPart);
}

gesture::ContactFrame buildFrame(
    const gesture::ptp::SynapticsFrame& decoded,
    AppState& state,
    std::int64_t nowNs) {

    gesture::ContactFrame frame{};
    frame.timestampNs = nowNs;
    frame.sequence = state.sequence++;
    frame.reportedContactCount = decoded.reportedContactCount;
    frame.contactCount = decoded.reportedContactCount;
    frame.scanTime = decoded.scanTime;
    frame.panelWidthMm = kPanelWidthMm;
    frame.panelHeightMm = kPanelHeightMm;
    for (std::size_t index = 0; index < frame.contacts.size(); ++index) {
        const auto& source = decoded.contacts[index];
        auto& target = frame.contacts[index];
        target.id = static_cast<std::uint16_t>(source.id);
        target.x = std::clamp(
            static_cast<double>(source.rawX) / kLogicalMaxX,
            0.0,
            1.0);
        target.y = std::clamp(
            static_cast<double>(source.rawY) / kLogicalMaxY,
            0.0,
            1.0);
        target.tip = source.tip;
        target.confidence = source.confidence;
    }
    return frame;
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message != WM_INPUT) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    auto* state = reinterpret_cast<AppState*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!state) {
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

    gesture::ptp::SynapticsFrame decoded{};
    if (!gesture::ptp::decodeSynapticsPtpReport(
            raw->data.hid.bRawData,
            raw->data.hid.dwSizeHid,
            decoded)) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    const auto frame = buildFrame(
        decoded,
        *state,
        timestampNs(counter, state->qpcFrequency));
    const auto update = state->detector.process(frame);

    if (update.phase == gesture::GesturePhase::Idle) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    std::string line = (
        std::string("phase=") + phaseName(update.phase) +
        " axis=" + std::to_string(static_cast<unsigned>(update.axis)) +
        " contacts=" + std::to_string(static_cast<unsigned>(update.activeContacts)) +
        " dx=" + std::to_string(update.displacementXMm) +
        " dy=" + std::to_string(update.displacementYMm) +
        " page=" + std::to_string(update.pageProgress) +
        " overview=" + std::to_string(update.overviewProgress));
    if (update.command) {
        line += " command=";
        line += commandName(*update.command);
        line += " action=diagnostic-only";
    }
    if (update.phase == gesture::GesturePhase::Cancelled) {
        line += " cancel=";
        line += std::to_string(static_cast<unsigned>(update.cancelReason));
    }
    writeOutput(line);
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int main(int argc, char** argv) {
    std::int64_t seconds = 0;
    std::optional<std::string> logPath;
    for (int index = 1; index < argc; ++index) {
        if (std::string_view(argv[index]) == "--log" && index + 1 < argc) {
            logPath = argv[++index];
        } else if (std::string_view(argv[index]) == "--seconds" && index + 1 < argc) {
            seconds = std::strtoll(argv[++index], nullptr, 10);
        }
    }
    if (logPath) {
        gLogStream.emplace(*logPath, std::ios::out | std::ios::app);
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
        L"Gesture Raw Input Agent",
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

    AppState state;
    state.detector.setNavigationContext(gesture::NavigationContext{3, 1});
    QueryPerformanceFrequency(&state.qpcFrequency);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));

    RAWINPUTDEVICE device{};
    device.usUsagePage = 0x0D;
    device.usUsage = 0x05;
    device.dwFlags = RIDEV_INPUTSINK;
    device.hwndTarget = window;
    if (!RegisterRawInputDevices(&device, 1, sizeof(device))) {
        std::fprintf(stderr, "RegisterRawInputDevices failed: %lu\n", GetLastError());
        return 1;
    }

    writeOutput(std::string("raw input agent running") + (seconds > 0 ? " (timed)" : ""));

    const auto deadline = seconds > 0
        ? std::optional<std::chrono::steady_clock::time_point>(
              std::chrono::steady_clock::now() + std::chrono::seconds(seconds))
        : std::nullopt;

    MSG message{};
    for (;;) {
        if (deadline && std::chrono::steady_clock::now() >= *deadline) {
            break;
        }
        const auto waitResult = MsgWaitForMultipleObjects(
            0,
            nullptr,
            FALSE,
            deadline
                ? static_cast<DWORD>(std::max<std::int64_t>(
                      0,
                      std::chrono::duration_cast<std::chrono::milliseconds>(
                          *deadline - std::chrono::steady_clock::now()).count()))
                : INFINITE,
            QS_ALLINPUT);
        if (waitResult == WAIT_TIMEOUT) {
            break;
        }
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    writeOutput("agent stopped");
    return 0;
}
