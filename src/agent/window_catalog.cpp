#include "gesture/agent/window_catalog.hpp"

#include <dwmapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <string_view>
#include <vector>

namespace gesture::agent {
namespace {

template <typename T>
using ComPtr = std::unique_ptr<T, void (*)(T*)>;

template <typename T>
ComPtr<T> adoptCom(T* value) noexcept {
    return ComPtr<T>(value, [](T* item) {
        if (item) {
            item->Release();
        }
    });
}

std::wstring processPathForWindow(HWND hwnd, std::uint32_t processId) {
    (void)hwnd;
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) {
        return {};
    }

    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    const auto succeeded = QueryFullProcessImageNameW(process, 0, path.data(), &size);
    CloseHandle(process);
    if (!succeeded) {
        return {};
    }
    path.resize(size);
    return path;
}

std::wstring appUserModelId(HWND hwnd) {
    ComPtr<IPropertyStore> store{nullptr, [](IPropertyStore*) {}};
    IPropertyStore* rawStore = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&rawStore)))) {
        return {};
    }
    store = adoptCom(rawStore);

    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring result;
    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) &&
        value.vt == VT_LPWSTR &&
        value.pwszVal) {
        result = value.pwszVal;
    }
    PropVariantClear(&value);
    return result;
}

bool isCloaked(HWND hwnd) noexcept {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(
               hwnd,
               DWMWA_CLOAKED,
               &cloaked,
               sizeof(cloaked))) &&
        cloaked != 0;
}

bool isShellWindow(HWND hwnd) noexcept {
    wchar_t className[256]{};
    if (GetClassNameW(hwnd, className, static_cast<int>(std::size(className))) == 0) {
        return false;
    }
    constexpr std::wstring_view ignored[] = {
        L"Progman",
        L"WorkerW",
        L"Shell_TrayWnd",
        L"Shell_SecondaryTrayWnd",
        L"Windows.UI.Core.CoreWindow",
        L"ForegroundStaging",
    };
    return std::any_of(std::begin(ignored), std::end(ignored), [&](std::wstring_view value) {
        return value == className;
    });
}

RECT frameBounds(HWND hwnd) noexcept {
    RECT bounds{};
    if (FAILED(DwmGetWindowAttribute(
            hwnd,
            DWMWA_EXTENDED_FRAME_BOUNDS,
            &bounds,
            sizeof(bounds)))) {
        GetWindowRect(hwnd, &bounds);
    }
    return bounds;
}

bool nearlyEqual(int a, int b, int tolerance = 2) noexcept {
    return std::abs(a - b) <= tolerance;
}

bool isFullscreen(const RECT& bounds, const MONITORINFO& monitorInfo) noexcept {
    return nearlyEqual(bounds.left, monitorInfo.rcMonitor.left) &&
        nearlyEqual(bounds.top, monitorInfo.rcMonitor.top) &&
        nearlyEqual(bounds.right, monitorInfo.rcMonitor.right) &&
        nearlyEqual(bounds.bottom, monitorInfo.rcMonitor.bottom);
}

std::wstring normalizeIdentity(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t character) {
        if (character >= L'A' && character <= L'Z') {
            return static_cast<wchar_t>(character - L'A' + L'a');
        }
        if (character == L'/') {
            return L'\\';
        }
        return character;
    });
    return value;
}

struct EnumerationContext {
    HWND foreground{};
    std::uint32_t ownProcessId{};
    IVirtualDesktopManager* desktopManager{};
    HMONITOR targetMonitor{};
    std::vector<WindowRecord>* windows{};
};

BOOL CALLBACK enumerateWindow(HWND hwnd, LPARAM parameter) {
    auto& context = *reinterpret_cast<EnumerationContext*>(parameter);

    if (!IsWindowVisible(hwnd) || isShellWindow(hwnd) || isCloaked(hwnd)) {
        return TRUE;
    }

    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((style & WS_EX_TOOLWINDOW) != 0 || GetWindow(hwnd, GW_OWNER) != nullptr) {
        return TRUE;
    }

    std::uint32_t processId = 0;
    GetWindowThreadProcessId(hwnd, reinterpret_cast<DWORD*>(&processId));
    if (processId == 0 || processId == context.ownProcessId) {
        return TRUE;
    }

    if (context.desktopManager) {
        BOOL onCurrentDesktop = TRUE;
        if (SUCCEEDED(context.desktopManager->IsWindowOnCurrentVirtualDesktop(
                hwnd,
                &onCurrentDesktop)) &&
            !onCurrentDesktop) {
            return TRUE;
        }
    }

    const auto bounds = frameBounds(hwnd);
    if (bounds.right - bounds.left < 16 || bounds.bottom - bounds.top < 16) {
        return TRUE;
    }

    const auto monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!monitor) {
        return TRUE;
    }

    MONITORINFO monitorInfo{sizeof(MONITORINFO)};
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        return TRUE;
    }

    auto identity = appUserModelId(hwnd);
    const auto executable = processPathForWindow(hwnd, processId);
    if (identity.empty()) {
        identity = executable.empty()
            ? L"pid:" + std::to_wstring(processId)
            : executable;
    }

    context.windows->push_back(WindowRecord{
        hwnd,
        processId,
        normalizeIdentity(std::move(identity)),
        normalizeIdentity(executable),
        monitor,
        bounds,
        hwnd == context.foreground,
        IsZoomed(hwnd) != 0,
        isFullscreen(bounds, monitorInfo),
        IsIconic(hwnd) != 0});
    return TRUE;
}

} // namespace

std::optional<WindowCatalogSnapshot> captureWindowCatalog(std::wstring& error) {
    POINT cursor{};
    if (!GetCursorPos(&cursor)) {
        error = L"GetCursorPos failed";
        return std::nullopt;
    }

    const auto targetMonitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO targetInfo{sizeof(MONITORINFO)};
    if (!targetMonitor || !GetMonitorInfoW(targetMonitor, &targetInfo)) {
        error = L"cannot query target monitor";
        return std::nullopt;
    }

    IVirtualDesktopManager* rawDesktopManager = nullptr;
    if (FAILED(CoCreateInstance(
            CLSID_VirtualDesktopManager,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_IVirtualDesktopManager,
            reinterpret_cast<void**>(&rawDesktopManager)))) {
        rawDesktopManager = nullptr;
    }
    auto desktopManager = adoptCom(rawDesktopManager);

    WindowCatalogSnapshot snapshot{};
    snapshot.targetMonitor = targetMonitor;
    snapshot.targetMonitorBounds = targetInfo.rcMonitor;
    snapshot.targetMonitorWorkArea = targetInfo.rcWork;

    EnumerationContext context{};
    context.foreground = GetForegroundWindow();
    context.ownProcessId = GetCurrentProcessId();
    context.desktopManager = desktopManager.get();
    context.targetMonitor = targetMonitor;
    context.windows = &snapshot.windows;

    if (!EnumWindows(enumerateWindow, reinterpret_cast<LPARAM>(&context))) {
        error = L"EnumWindows failed";
        return std::nullopt;
    }

    return snapshot;
}

bool isTargetMonitorWindow(const WindowRecord& window, HMONITOR targetMonitor) noexcept {
    return window.monitor == targetMonitor;
}

std::vector<AppPage> buildAppPages(
    const WindowCatalogSnapshot& snapshot,
    const std::vector<std::wstring>& preferredOrder) {

    std::unordered_map<std::wstring, WindowRecord> representatives;
    std::vector<std::wstring> discoveryOrder;

    for (const auto& window : snapshot.windows) {
        if (!isTargetMonitorWindow(window, snapshot.targetMonitor) ||
            (!window.maximized && !window.fullscreen)) {
            continue;
        }

        auto [iterator, inserted] = representatives.try_emplace(window.appIdentity, window);
        if (inserted) {
            discoveryOrder.push_back(window.appIdentity);
            continue;
        }

        auto& representative = iterator->second;
        if (window.foreground && !representative.foreground) {
            representative = window;
        }
    }

    std::vector<AppPage> pages;
    pages.reserve(representatives.size());
    for (const auto& appIdentity : preferredOrder) {
        const auto found = representatives.find(appIdentity);
        if (found != representatives.end()) {
            pages.push_back(AppPage{appIdentity, found->second});
            representatives.erase(found);
        }
    }
    for (const auto& appIdentity : discoveryOrder) {
        const auto found = representatives.find(appIdentity);
        if (found != representatives.end()) {
            pages.push_back(AppPage{appIdentity, found->second});
            representatives.erase(found);
        }
    }
    return pages;
}

std::optional<std::size_t> findForegroundPageIndex(
    const std::vector<AppPage>& pages,
    HWND foregroundWindow) noexcept {

    if (!foregroundWindow) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < pages.size(); ++i) {
        if (pages[i].representative.foreground ||
            pages[i].representative.hwnd == foregroundWindow) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace gesture::agent

