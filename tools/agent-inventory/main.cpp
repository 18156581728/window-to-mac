#include "gesture/agent/window_catalog.hpp"

#include <Windows.h>

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::string utf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const auto size = WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        result.data(),
        size,
        nullptr,
        nullptr);
    return result;
}

void printRect(const RECT& rect) {
    std::cout << rect.left << "," << rect.top << " "
              << rect.right - rect.left << "x" << rect.bottom - rect.top;
}

} // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const auto comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult)) {
        std::cerr << "CoInitializeEx failed: 0x" << std::hex
                  << static_cast<unsigned long>(comResult) << '\n';
        return 1;
    }

    std::wstring error;
    const auto snapshot = gesture::agent::captureWindowCatalog(error);
    if (!snapshot) {
        std::cerr << "catalog failed: " << utf8(error) << '\n';
        CoUninitialize();
        return 1;
    }

    std::cout << "target monitor: ";
    printRect(snapshot->targetMonitorBounds);
    std::cout << ", work area: ";
    printRect(snapshot->targetMonitorWorkArea);
    std::cout << ", windows: " << snapshot->windows.size() << "\n";

    std::vector<gesture::agent::WindowRecord> targetWindows;
    for (const auto& window : snapshot->windows) {
        if (gesture::agent::isTargetMonitorWindow(window, snapshot->targetMonitor)) {
            targetWindows.push_back(window);
        }
    }

    std::cout << "target windows: " << targetWindows.size() << "\n";
    for (const auto& window : targetWindows) {
        std::cout << (window.maximized || window.fullscreen ? "[page] " : "[window] ")
                  << "app=" << utf8(window.appIdentity)
                  << " pid=" << window.processId
                  << " bounds=";
        printRect(window.frameBounds);
        std::cout << '\n';
    }

    const auto pages = gesture::agent::buildAppPages(*snapshot);
    std::cout << "app pages: " << pages.size() << "\n";
    for (std::size_t i = 0; i < pages.size(); ++i) {
        std::cout << "  " << i << ": " << utf8(pages[i].appIdentity)
                  << (pages[i].representative.foreground ? " [foreground]" : "")
                  << '\n';
    }

    CoUninitialize();
    return 0;
}

