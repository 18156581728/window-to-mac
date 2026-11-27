#pragma once

#include <Windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gesture::agent {

struct WindowRecord {
    HWND hwnd{};
    std::uint32_t processId{};
    std::wstring appIdentity;
    std::wstring executablePath;
    HMONITOR monitor{};
    RECT frameBounds{};
    bool foreground{};
    bool maximized{};
    bool fullscreen{};
    bool minimized{};
};

struct WindowCatalogSnapshot {
    HMONITOR targetMonitor{};
    RECT targetMonitorBounds{};
    RECT targetMonitorWorkArea{};
    std::vector<WindowRecord> windows;
};

[[nodiscard]] std::optional<WindowCatalogSnapshot> captureWindowCatalog(
    std::wstring& error);

[[nodiscard]] bool isTargetMonitorWindow(
    const WindowRecord& window,
    HMONITOR targetMonitor) noexcept;

struct AppPage {
    std::wstring appIdentity;
    WindowRecord representative;
};

[[nodiscard]] std::vector<AppPage> buildAppPages(
    const WindowCatalogSnapshot& snapshot,
    const std::vector<std::wstring>& preferredOrder = {});

[[nodiscard]] std::optional<std::size_t> findForegroundPageIndex(
    const std::vector<AppPage>& pages,
    HWND foregroundWindow) noexcept;

} // namespace gesture::agent

