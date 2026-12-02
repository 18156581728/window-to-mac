#include "gesture/agent/overlays.hpp"
#include "gesture/agent/settings.hpp"
#include "gesture/agent/window_catalog.hpp"
#include "gesture/gesture_detector.hpp"
#include "gesture/page_slide.hpp"
#include "gesture/ptp/synaptics_report.hpp"
#include "gesture/types.hpp"

#include <Windows.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr wchar_t kHostClassName[] = L"PtpGestureAgentHostWindow";
constexpr wchar_t kSettingsClassName[] = L"PtpGestureAgentSettingsWindow";
constexpr wchar_t kMutexName[] = L"Local\\PtpGestureAgentHost";
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kOpenSettingsMessage = WM_APP + 2;
constexpr UINT_PTR kTrayId = 1;
constexpr int kAppIconResource = 101;

constexpr UINT kMenuToggle = 2001;
constexpr UINT kMenuSettings = 2002;
constexpr UINT kMenuPageSlide = 2003;
constexpr UINT kMenuOverview = 2004;
constexpr UINT kMenuPreviewOverview = 2005;
constexpr UINT kMenuExit = 2006;

constexpr int kControlEnable = 3001;
constexpr int kControlPageSlide = 3002;
constexpr int kControlOverview = 3003;
constexpr int kControlAutoStart = 3004;
constexpr int kControlWindowsSettings = 3005;
constexpr int kControlPreviewOverview = 3006;
constexpr int kControlClose = 3007;
constexpr int kControlPreviewPage = 3008;
constexpr int kControlStatus = 3101;
constexpr int kControlHint = 3102;

constexpr double kPanelWidthMm = 117.0;
constexpr double kPanelHeightMm = 72.0;
constexpr double kLogicalMaxX = 1404.0;
constexpr double kLogicalMaxY = 864.0;

class SettingsWindow;
class Runtime;
using AgentSettings = gesture::agent::AgentSettings;

HICON loadAppIcon(HINSTANCE instance, int size) {
    return reinterpret_cast<HICON>(LoadImageW(
        instance,
        MAKEINTRESOURCEW(kAppIconResource),
        IMAGE_ICON,
        size,
        size,
        LR_DEFAULTCOLOR | LR_SHARED));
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

struct SettingsWindowState {
    HWND window{};
    SettingsWindow* owner{};
    HWND enableCheckbox{};
    HWND pageSlideCheckbox{};
    HWND overviewCheckbox{};
    HWND autoStartCheckbox{};
    HWND status{};
    HWND hint{};
    HFONT titleFont{};
    HFONT bodyFont{};
    HFONT smallFont{};
    HBRUSH backgroundBrush{};
};

class SettingsWindow {
public:
    explicit SettingsWindow(Runtime& runtime);
    ~SettingsWindow();

    [[nodiscard]] bool create(HINSTANCE instance);
    void show();
    void refresh();
    void destroy();

private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void createFonts();
    void createControls(HWND window);
    void onCommand(int command);

    Runtime& runtime_;
    SettingsWindowState state_{};
    HINSTANCE instance_{};
    bool classRegistered_{};
};

class Runtime {
public:
    Runtime(AgentSettings settings, bool diagnostic, std::optional<std::string> logPath);
    ~Runtime();

    [[nodiscard]] bool initialize(HINSTANCE instance);
    void shutdown();
    [[nodiscard]] int run(std::int64_t seconds);
    void openSettings();
    void refreshSettings();
    void applySettings(bool persist);
    void toggleEnabled();
    void togglePageSlide();
    void toggleOverview();
    void previewPageSlide();
    void previewOverview();
    void writeLine(const std::string& line);

    [[nodiscard]] const AgentSettings& settings() const noexcept {
        return settings_;
    }
    [[nodiscard]] AgentSettings& mutableSettings() noexcept {
        return settings_;
    }

private:
    static LRESULT CALLBACK hostProcedure(
        HWND window,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);
    LRESULT handleHostMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void addTrayIcon();
    void removeTrayIcon();
    void showTrayMenu(POINT point);
    void handleRawInput(LPARAM lParam);
    void onGestureCandidate();
    void onGestureUpdate(
        const gesture::ContactFrame& frame,
        const gesture::GestureUpdate& update);
    void handleHorizontalTracking(const gesture::GestureUpdate& update);
    void handleVerticalTracking(const gesture::GestureUpdate& update);
    void completeHorizontal(const gesture::GestureUpdate& update);
    void settleHorizontalTo(std::size_t targetPage);
    void completeVertical(const gesture::GestureUpdate& update);
    void cancelCurrentGesture();
    void captureCurrentDesktop();
    [[nodiscard]] std::size_t currentPageIndex() const noexcept;
    [[nodiscard]] std::wstring currentForegroundIdentity() const;
    void rememberPageOrder();
    void hideOverlays();
    [[nodiscard]] gesture::ContactFrame buildFrame(
        const gesture::ptp::SynapticsFrame& decoded,
        std::int64_t nowNs);

    HINSTANCE instance_{};
    HWND host_{};
    UINT taskbarCreatedMessage_{};
    bool trayAdded_{};
    AgentSettings settings_;
    bool diagnostic_{};
    std::optional<std::ofstream> log_;
    gesture::GestureDetector detector_;
    gesture::GesturePhase lastGesturePhase_{gesture::GesturePhase::Idle};
    std::uint32_t frameSequence_{};
    LARGE_INTEGER qpcFrequency_{};
    bool gestureCatalogCaptured_{};
    std::optional<gesture::agent::WindowCatalogSnapshot> gestureCatalog_;
    std::vector<gesture::agent::AppPage> pages_;
    std::vector<std::wstring> pageOrder_;
    std::size_t currentPage_{};
    std::wstring currentPageIdentity_;
    std::optional<std::chrono::steady_clock::time_point> lastPageNavigation_;
    std::wstring foregroundIdentity_;
    std::wstring activeOverviewIdentity_;
    std::optional<gesture::agent::OverviewMode> activeOverviewMode_;
    bool pageSlideVisible_{};
    double pageSlideGestureProgressBase_{};
    bool overviewVisible_{};
    bool overviewOpenedThisGesture_{};
    bool overviewTrackingThisGesture_{};
    gesture::agent::PageSlideOverlay pageSlideOverlay_;
    gesture::agent::WindowOverviewOverlay overviewOverlay_;
    SettingsWindow settingsWindow_;
};

SettingsWindow::SettingsWindow(Runtime& runtime) : runtime_(runtime) {}

SettingsWindow::~SettingsWindow() {
    destroy();
}

bool SettingsWindow::create(HINSTANCE instance) {
    instance_ = instance;
    const auto windowClass = L"PtpGestureAgentSettingsWindow";
    WNDCLASSEXW definition{};
    definition.cbSize = sizeof(definition);
    definition.hInstance = instance;
    definition.lpfnWndProc = procedure;
    definition.lpszClassName = windowClass;
    definition.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    definition.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    definition.hIcon = loadAppIcon(instance, 32);
    definition.hIconSm = loadAppIcon(instance, 16);
    if (!classRegistered_) {
        if (!RegisterClassExW(&definition) &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        classRegistered_ = true;
    }

    state_.owner = this;
    state_.backgroundBrush = CreateSolidBrush(RGB(250, 251, 253));
    state_.window = CreateWindowExW(
        WS_EX_APPWINDOW,
        windowClass,
        L"四指手势设置",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        680,
        520,
        nullptr,
        nullptr,
        instance,
        &state_);
    if (!state_.window) {
        return false;
    }
    SendMessageW(
        state_.window,
        WM_SETICON,
        ICON_SMALL,
        reinterpret_cast<LPARAM>(loadAppIcon(instance, 16)));
    SendMessageW(
        state_.window,
        WM_SETICON,
        ICON_BIG,
        reinterpret_cast<LPARAM>(loadAppIcon(instance, 32)));
    createFonts();
    createControls(state_.window);
    refresh();
    return true;
}

void SettingsWindow::show() {
    if (!state_.window) {
        return;
    }
    refresh();
    POINT point{};
    if (GetCursorPos(&point)) {
        const auto monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof(info)};
        if (monitor && GetMonitorInfoW(monitor, &info)) {
            RECT bounds{};
            GetWindowRect(state_.window, &bounds);
            const auto width = bounds.right - bounds.left;
            const auto height = bounds.bottom - bounds.top;
            const auto x = info.rcWork.left +
                (info.rcWork.right - info.rcWork.left - width) / 2;
            const auto y = info.rcWork.top +
                (info.rcWork.bottom - info.rcWork.top - height) / 2;
            SetWindowPos(
                state_.window,
                nullptr,
                x,
                y,
                0,
                0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    ShowWindow(state_.window, SW_SHOWNORMAL);
    BringWindowToTop(state_.window);
    SetWindowPos(
        state_.window,
        HWND_TOP,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(state_.window);
}

void SettingsWindow::refresh() {
    if (!state_.window || !state_.owner) {
        return;
    }
    const auto& settings = runtime_.settings();
    Button_SetCheck(
        state_.enableCheckbox,
        settings.enabled ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(
        state_.pageSlideCheckbox,
        settings.pageSlide ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(
        state_.overviewCheckbox,
        settings.windowOverview ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(
        state_.autoStartCheckbox,
        settings.autoStart ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(state_.pageSlideCheckbox, settings.enabled);
    EnableWindow(state_.overviewCheckbox, settings.enabled);
    SetWindowTextW(
        state_.status,
        settings.enabled
            ? L"四指手势正在后台运行"
            : L"四指手势已暂停");
}

void SettingsWindow::destroy() {
    if (state_.window) {
        DestroyWindow(state_.window);
        state_.window = nullptr;
    }
    if (state_.titleFont) {
        DeleteObject(state_.titleFont);
        state_.titleFont = nullptr;
    }
    if (state_.bodyFont) {
        DeleteObject(state_.bodyFont);
        state_.bodyFont = nullptr;
    }
    if (state_.smallFont) {
        DeleteObject(state_.smallFont);
        state_.smallFont = nullptr;
    }
    if (state_.backgroundBrush) {
        DeleteObject(state_.backgroundBrush);
        state_.backgroundBrush = nullptr;
    }
}

void SettingsWindow::createFonts() {
    state_.titleFont = CreateFontW(
        -28, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    state_.bodyFont = CreateFontW(
        -19, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    state_.smallFont = CreateFontW(
        -17, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

void SettingsWindow::createControls(HWND window) {
    const auto createStatic = [&](const wchar_t* text, int x, int y, int width, int height) {
        return CreateWindowExW(
            0,
            L"STATIC",
            text,
            WS_CHILD | WS_VISIBLE,
            x,
            y,
            width,
            height,
            window,
            nullptr,
            instance_,
            nullptr);
    };

    auto title = createStatic(L"四指手势", 30, 22, 360, 42);
    SendMessageW(title, WM_SETFONT, reinterpret_cast<WPARAM>(state_.titleFont), TRUE);
    auto subtitle = createStatic(
        L"整屏页面切换与 Windows 窗口总览",
        31,
        63,
        450,
        26);
    SendMessageW(subtitle, WM_SETFONT, reinterpret_cast<WPARAM>(state_.smallFont), TRUE);

    state_.status = createStatic(L"", 31, 103, 430, 28);
    SendMessageW(
        state_.status,
        WM_SETFONT,
        reinterpret_cast<WPARAM>(state_.bodyFont),
        TRUE);

    state_.enableCheckbox = CreateWindowExW(
        0, L"BUTTON", L"启用四指手势",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        32, 148, 350, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlEnable)),
        instance_, nullptr);
    state_.pageSlideCheckbox = CreateWindowExW(
        0, L"BUTTON", L"四指左右滑：整屏切换应用页面",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        52, 188, 430, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlPageSlide)),
        instance_, nullptr);
    state_.overviewCheckbox = CreateWindowExW(
        0, L"BUTTON", L"四指上滑：窗口总览    四指下滑：当前应用窗口",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        52, 226, 470, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlOverview)),
        instance_, nullptr);
    state_.autoStartCheckbox = CreateWindowExW(
        0, L"BUTTON", L"登录 Windows 后自动启动",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        32, 266, 380, 30, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlAutoStart)),
        instance_, nullptr);
    for (const auto checkbox : {
             state_.enableCheckbox,
             state_.pageSlideCheckbox,
             state_.overviewCheckbox,
             state_.autoStartCheckbox}) {
        SendMessageW(
            checkbox,
            WM_SETFONT,
            reinterpret_cast<WPARAM>(state_.bodyFont),
            TRUE);
    }

    state_.hint = createStatic(
        L"提示：为避免 Windows 自己响应四指手势，请在\n"
        L"设置 > 蓝牙和设备 > 触摸板 > 三指和四指手势中，\n"
        L"将四指手势设为“无”。",
        32,
        306,
        480,
        74);
    SendMessageW(state_.hint, WM_SETFONT, reinterpret_cast<WPARAM>(state_.smallFont), TRUE);

    auto windowsSettings = CreateWindowExW(
        0, L"BUTTON", L"打开 Windows 触摸板设置",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        24, 414, 226, 34, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlWindowsSettings)),
        instance_, nullptr);
    auto preview = CreateWindowExW(
        0, L"BUTTON", L"测试整屏切页",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        258, 414, 130, 34, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlPreviewPage)),
        instance_, nullptr);
    auto overview = CreateWindowExW(
        0, L"BUTTON", L"测试窗口总览",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        396, 414, 130, 34, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlPreviewOverview)),
        instance_, nullptr);
    auto close = CreateWindowExW(
        0, L"BUTTON", L"关闭",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        534, 414, 96, 34, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kControlClose)),
        instance_, nullptr);
    for (const auto button : {windowsSettings, preview, overview, close}) {
        SendMessageW(
            button,
            WM_SETFONT,
            reinterpret_cast<WPARAM>(state_.bodyFont),
            TRUE);
    }
}

void SettingsWindow::onCommand(int command) {
    auto& settings = runtime_.mutableSettings();
    switch (command) {
    case kControlEnable:
        settings.enabled = Button_GetCheck(state_.enableCheckbox) == BST_CHECKED;
        runtime_.applySettings(true);
        break;
    case kControlPageSlide:
        settings.pageSlide = Button_GetCheck(state_.pageSlideCheckbox) == BST_CHECKED;
        runtime_.applySettings(true);
        break;
    case kControlOverview:
        settings.windowOverview = Button_GetCheck(state_.overviewCheckbox) == BST_CHECKED;
        runtime_.applySettings(true);
        break;
    case kControlAutoStart:
        settings.autoStart = Button_GetCheck(state_.autoStartCheckbox) == BST_CHECKED;
        runtime_.applySettings(true);
        break;
    case kControlWindowsSettings:
        gesture::agent::openWindowsTouchpadSettings();
        break;
    case kControlPreviewOverview:
        runtime_.previewOverview();
        break;
    case kControlPreviewPage:
        runtime_.previewPageSlide();
        break;
    case kControlClose:
        ShowWindow(state_.window, SW_HIDE);
        break;
    default:
        break;
    }
    refresh();
}

LRESULT CALLBACK SettingsWindow::procedure(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {

    auto* state = reinterpret_cast<SettingsWindowState*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = reinterpret_cast<SettingsWindowState*>(create->lpCreateParams);
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(state));
    }
    return state && state->owner
        ? state->owner->handle(window, message, wParam, lParam)
        : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT SettingsWindow::handle(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {

    switch (message) {
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED || HIWORD(wParam) == 0) {
            onCommand(LOWORD(wParam));
        }
        return 0;
    case WM_CTLCOLORSTATIC: {
        const auto device = reinterpret_cast<HDC>(wParam);
        SetBkColor(device, RGB(250, 251, 253));
        SetTextColor(device, RGB(35, 39, 46));
        return reinterpret_cast<LRESULT>(state_.backgroundBrush);
    }
    case WM_CLOSE:
        ShowWindow(window, SW_HIDE);
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

Runtime::Runtime(
    AgentSettings settings,
    bool diagnostic,
    std::optional<std::string> logPath)
    : settings_(settings),
      diagnostic_(diagnostic),
      settingsWindow_(*this) {

    detector_.setNavigationContext(gesture::NavigationContext{});
    if (logPath) {
        log_.emplace(*logPath, std::ios::out | std::ios::app);
    }
}

Runtime::~Runtime() {
    shutdown();
}

bool Runtime::initialize(HINSTANCE instance) {
    instance_ = instance;
    QueryPerformanceFrequency(&qpcFrequency_);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW hostClass{};
    hostClass.cbSize = sizeof(hostClass);
    hostClass.hInstance = instance;
    hostClass.lpfnWndProc = hostProcedure;
    hostClass.lpszClassName = kHostClassName;
    if (!RegisterClassExW(&hostClass)) {
        return false;
    }

    host_ = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        kHostClassName,
        L"PTP Gesture Agent",
        WS_POPUP,
        0,
        0,
        0,
        0,
        nullptr,
        nullptr,
        instance,
        this);
    if (!host_) {
        return false;
    }

    RAWINPUTDEVICE device{};
    device.usUsagePage = 0x0D;
    device.usUsage = 0x05;
    device.dwFlags = RIDEV_INPUTSINK;
    device.hwndTarget = host_;
    if (!RegisterRawInputDevices(&device, 1, sizeof(device))) {
        return false;
    }

    if (!settingsWindow_.create(instance)) {
        return false;
    }

    taskbarCreatedMessage_ = RegisterWindowMessageW(L"TaskbarCreated");
    addTrayIcon();
    writeLine("gesture agent running");
    return true;
}

void Runtime::shutdown() {
    hideOverlays();
    removeTrayIcon();
    settingsWindow_.destroy();
    if (host_) {
        DestroyWindow(host_);
        host_ = nullptr;
    }
}

int Runtime::run(std::int64_t seconds) {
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
            if (message.message == WM_QUIT) {
                writeLine("gesture agent stopped");
                return static_cast<int>(message.wParam);
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    writeLine("gesture agent stopped");
    return 0;
}

void Runtime::writeLine(const std::string& line) {
    if (diagnostic_) {
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
    }
    if (log_ && log_->is_open()) {
        *log_ << line << '\n';
        log_->flush();
    }
}

void Runtime::openSettings() {
    settingsWindow_.show();
}

void Runtime::refreshSettings() {
    settingsWindow_.refresh();
}

void Runtime::applySettings(bool persist) {
    if (persist) {
        gesture::agent::saveSettings(settings_);
        settings_.autoStart = gesture::agent::isAutoStartEnabled();
    }
    if (!settings_.enabled) {
        hideOverlays();
    } else {
        if (!settings_.pageSlide) {
            pageSlideOverlay_.hide();
            pageSlideVisible_ = false;
        }
        if (!settings_.windowOverview) {
            overviewOverlay_.hide();
            overviewVisible_ = false;
            overviewOpenedThisGesture_ = false;
            overviewTrackingThisGesture_ = false;
            activeOverviewMode_.reset();
        }
    }
    if (!settings_.enabled) {
        detector_.reset();
        lastGesturePhase_ = gesture::GesturePhase::Idle;
    }
    settingsWindow_.refresh();
}

void Runtime::toggleEnabled() {
    settings_.enabled = !settings_.enabled;
    applySettings(true);
}

void Runtime::togglePageSlide() {
    settings_.pageSlide = !settings_.pageSlide;
    applySettings(true);
}

void Runtime::toggleOverview() {
    settings_.windowOverview = !settings_.windowOverview;
    applySettings(true);
}

void Runtime::previewPageSlide() {
    if (!settings_.enabled || !settings_.pageSlide) {
        return;
    }
    if (overviewVisible_) {
        overviewOverlay_.hide();
        overviewVisible_ = false;
        overviewOpenedThisGesture_ = false;
        overviewTrackingThisGesture_ = false;
        activeOverviewMode_.reset();
    }
    gestureCatalogCaptured_ = false;
    captureCurrentDesktop();
    if (pages_.size() < 2) {
        return;
    }

    pageSlideOverlay_.hide();
    pageSlideVisible_ = false;
    currentPage_ = currentPageIndex();
    const auto targetPage =
        currentPage_ + 1 < pages_.size() ? currentPage_ + 1 : currentPage_ - 1;
    if (!pageSlideOverlay_.begin(*gestureCatalog_, pages_, currentPage_)) {
        return;
    }
    pageSlideOverlay_.update(targetPage > currentPage_ ? -0.08 : 0.08);
    const auto changesPage = targetPage != currentPageIndex();
    pageSlideOverlay_.settleTo(targetPage, changesPage);
    currentPage_ = targetPage;
    currentPageIdentity_ = pages_[targetPage].appIdentity;
    lastPageNavigation_ = std::chrono::steady_clock::now();
    detector_.setNavigationContext(
        gesture::NavigationContext{pages_.size(), currentPage_});
}

void Runtime::previewOverview() {
    if (!settings_.enabled || !settings_.windowOverview) {
        return;
    }
    pageSlideOverlay_.hide();
    pageSlideVisible_ = false;
    gestureCatalogCaptured_ = false;
    captureCurrentDesktop();
    if (!gestureCatalog_) {
        return;
    }
    const auto mode = gesture::agent::OverviewMode::AllWindows;
    overviewOverlay_.hide();
    if (overviewOverlay_.begin(*gestureCatalog_, mode, {}, 0.08)) {
        activeOverviewMode_ = mode;
        overviewVisible_ = true;
        overviewOpenedThisGesture_ = true;
        overviewTrackingThisGesture_ = false;
        overviewOverlay_.commit();
    }
}

void Runtime::addTrayIcon() {
    if (!host_ || trayAdded_) {
        return;
    }
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = host_;
    data.uID = kTrayId;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = kTrayMessage;
    data.hIcon = loadAppIcon(instance_, 16);
    if (!data.hIcon) {
        data.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    wcscpy_s(data.szTip, L"四指手势");
    if (Shell_NotifyIconW(NIM_ADD, &data)) {
        trayAdded_ = true;
        data.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data);
    }
}

void Runtime::removeTrayIcon() {
    if (!host_ || !trayAdded_) {
        return;
    }
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = host_;
    data.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &data);
    trayAdded_ = false;
}

void Runtime::showTrayMenu(POINT point) {
    auto menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    const auto statePrefix = settings_.enabled ? L"四指手势：已开启" : L"四指手势：已暂停";
    AppendMenuW(menu, MF_STRING, kMenuToggle, statePrefix);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuSettings, L"打开设置...");
    AppendMenuW(
        menu,
        MF_STRING | (settings_.pageSlide ? MF_CHECKED : 0),
        kMenuPageSlide,
        L"整屏页面切换");
    AppendMenuW(
        menu,
        MF_STRING | (settings_.windowOverview ? MF_CHECKED : 0),
        kMenuOverview,
        L"窗口总览手势");
    AppendMenuW(menu, MF_STRING, kMenuPreviewOverview, L"测试窗口总览");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuExit, L"退出");

    SetForegroundWindow(host_);
    const auto command = TrackPopupMenu(
        menu,
        TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
        point.x,
        point.y,
        0,
        host_,
        nullptr);
    DestroyMenu(menu);
    PostMessageW(host_, WM_NULL, 0, 0);

    switch (command) {
    case kMenuToggle:
        toggleEnabled();
        break;
    case kMenuSettings:
        openSettings();
        break;
    case kMenuPageSlide:
        togglePageSlide();
        break;
    case kMenuOverview:
        toggleOverview();
        break;
    case kMenuPreviewOverview:
        previewOverview();
        break;
    case kMenuExit:
        DestroyWindow(host_);
        break;
    default:
        break;
    }
}

gesture::ContactFrame Runtime::buildFrame(
    const gesture::ptp::SynapticsFrame& decoded,
    std::int64_t nowNs) {

    gesture::ContactFrame frame{};
    frame.timestampNs = nowNs;
    frame.sequence = frameSequence_++;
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

void Runtime::handleRawInput(LPARAM lParam) {
    UINT size = 0;
    if (GetRawInputData(
            reinterpret_cast<HRAWINPUT>(lParam),
            RID_INPUT,
            nullptr,
            &size,
            sizeof(RAWINPUTHEADER)) == UINT_MAX) {
        return;
    }

    std::vector<BYTE> buffer(size);
    if (GetRawInputData(
            reinterpret_cast<HRAWINPUT>(lParam),
            RID_INPUT,
            buffer.data(),
            &size,
            sizeof(RAWINPUTHEADER)) != size) {
        return;
    }

    const auto* raw = reinterpret_cast<const RAWINPUT*>(buffer.data());
    if (raw->header.dwType != RIM_TYPEHID) {
        return;
    }

    gesture::ptp::SynapticsFrame decoded{};
    if (!gesture::ptp::decodeSynapticsPtpReport(
            raw->data.hid.bRawData,
            raw->data.hid.dwSizeHid,
            decoded)) {
        return;
    }

    if (!settings_.enabled) {
        detector_.reset();
        lastGesturePhase_ = gesture::GesturePhase::Idle;
        return;
    }

    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    const auto frame = buildFrame(
        decoded,
        timestampNs(counter, qpcFrequency_));
    const auto update = detector_.process(frame);

    const auto startsNewCandidate =
        update.phase == gesture::GesturePhase::Candidate &&
        lastGesturePhase_ != gesture::GesturePhase::Candidate &&
        lastGesturePhase_ != gesture::GesturePhase::Tracking;
    if (startsNewCandidate) {
        onGestureCandidate();
    }
    onGestureUpdate(frame, update);
    lastGesturePhase_ = update.phase;
}

void Runtime::onGestureCandidate() {
    overviewOpenedThisGesture_ = false;
    overviewTrackingThisGesture_ = false;
    gestureCatalogCaptured_ = false;
    gestureCatalog_.reset();
    pages_.clear();
    foregroundIdentity_.clear();
}

void Runtime::captureCurrentDesktop() {
    if (gestureCatalogCaptured_) {
        return;
    }

    std::wstring error;
    auto catalog = gesture::agent::captureWindowCatalog(error);
    if (!catalog) {
        (void)error;
        writeLine("window catalog failed");
        detector_.setNavigationContext(gesture::NavigationContext{});
        gestureCatalogCaptured_ = true;
        return;
    }

    gestureCatalog_ = std::move(catalog);
    pages_ = gesture::agent::buildAppPages(*gestureCatalog_, pageOrder_);
    foregroundIdentity_ = currentForegroundIdentity();
    auto retainedRecentPage = false;
    if (lastPageNavigation_) {
        const auto age = std::chrono::steady_clock::now() - *lastPageNavigation_;
        if (age < std::chrono::milliseconds(900)) {
            const auto retained = std::find_if(
                pages_.begin(),
                pages_.end(),
                [&](const gesture::agent::AppPage& page) {
                    return page.appIdentity == currentPageIdentity_;
                });
            if (retained != pages_.end()) {
                currentPage_ = static_cast<std::size_t>(
                    std::distance(pages_.begin(), retained));
                retainedRecentPage = true;
            }
        }
    }
    if (!retainedRecentPage) {
        if (const auto foregroundPage = gesture::agent::findForegroundPageIndex(
                pages_,
                GetForegroundWindow())) {
            currentPage_ = *foregroundPage;
        }
    }
    if (!pages_.empty()) {
        currentPage_ = std::min(currentPage_, pages_.size() - 1);
        currentPageIdentity_ = pages_[currentPage_].appIdentity;
    } else {
        currentPage_ = 0;
        currentPageIdentity_.clear();
    }
    detector_.setNavigationContext(
        gesture::NavigationContext{pages_.size(), currentPage_});
    rememberPageOrder();
    gestureCatalogCaptured_ = true;
}

std::size_t Runtime::currentPageIndex() const noexcept {
    if (pages_.empty()) {
        return 0;
    }
    return std::min(currentPage_, pages_.size() - 1);
}

std::wstring Runtime::currentForegroundIdentity() const {
    if (!gestureCatalog_) {
        return {};
    }
    const auto foreground = GetForegroundWindow();
    for (const auto& window : gestureCatalog_->windows) {
        if (window.hwnd == foreground) {
            return window.appIdentity;
        }
    }
    for (const auto& window : gestureCatalog_->windows) {
        if (window.foreground) {
            return window.appIdentity;
        }
    }
    return {};
}

void Runtime::rememberPageOrder() {
    std::vector<std::wstring> order;
    order.reserve(pages_.size());
    for (const auto& page : pages_) {
        if (std::find(order.begin(), order.end(), page.appIdentity) == order.end()) {
            order.push_back(page.appIdentity);
        }
    }
    for (const auto& identity : pageOrder_) {
        if (std::find(order.begin(), order.end(), identity) == order.end()) {
            order.push_back(identity);
        }
    }
    pageOrder_ = std::move(order);
}

void Runtime::handleHorizontalTracking(const gesture::GestureUpdate& update) {
    if (!settings_.pageSlide) {
        return;
    }
    captureCurrentDesktop();
    if (overviewVisible_) {
        overviewOverlay_.hide();
        overviewVisible_ = false;
        overviewOpenedThisGesture_ = false;
        overviewTrackingThisGesture_ = false;
        activeOverviewMode_.reset();
    }
    if (pages_.empty()) {
        return;
    }
    if (!pageSlideVisible_) {
        pageSlideVisible_ = pageSlideOverlay_.begin(
            *gestureCatalog_,
            pages_,
            currentPageIndex());
        if (pageSlideVisible_) {
            pageSlideGestureProgressBase_ = pageSlideOverlay_.progress();
        }
    }
    if (pageSlideVisible_) {
        pageSlideOverlay_.update(
            pageSlideGestureProgressBase_ + update.pageProgress);
    }
}

void Runtime::handleVerticalTracking(const gesture::GestureUpdate& update) {
    if (!settings_.windowOverview) {
        return;
    }
    if (overviewVisible_ && !overviewOverlay_.isVisible()) {
        overviewVisible_ = false;
        overviewOpenedThisGesture_ = false;
        overviewTrackingThisGesture_ = false;
        activeOverviewMode_.reset();
        activeOverviewIdentity_.clear();
    }
    if (pageSlideVisible_ || pageSlideOverlay_.isVisible()) {
        pageSlideOverlay_.hide();
        pageSlideVisible_ = false;
        pageSlideGestureProgressBase_ = 0.0;
    }
    captureCurrentDesktop();
    if (!gestureCatalog_) {
        return;
    }

    const auto mode = update.overviewProgress >= 0.0
        ? gesture::agent::OverviewMode::AllWindows
        : gesture::agent::OverviewMode::CurrentApp;
    if (!overviewVisible_) {
        activeOverviewIdentity_ = foregroundIdentity_;
        overviewVisible_ = overviewOverlay_.begin(
            *gestureCatalog_,
            mode,
            activeOverviewIdentity_,
            update.overviewProgress);
        overviewOpenedThisGesture_ = overviewVisible_;
        activeOverviewMode_ = overviewVisible_
            ? std::optional<gesture::agent::OverviewMode>(mode)
            : std::nullopt;
    }
    if (overviewVisible_) {
        overviewTrackingThisGesture_ = true;
        overviewOverlay_.setReveal(update.overviewProgress);
    }
}

void Runtime::completeHorizontal(const gesture::GestureUpdate& update) {
    if (!settings_.pageSlide || !update.command || !pageSlideVisible_) {
        return;
    }

    auto direction = gesture::PageSlideSettleDirection::Nearest;
    if (*update.command == gesture::GestureCommand::NextPage) {
        direction = gesture::PageSlideSettleDirection::Next;
    } else if (*update.command == gesture::GestureCommand::PreviousPage) {
        direction = gesture::PageSlideSettleDirection::Previous;
    }

    const auto targetPage = gesture::pageSlideSettlePage(
        pageSlideOverlay_.pagePosition(),
        direction,
        pages_.size());
    settleHorizontalTo(targetPage);
}

void Runtime::settleHorizontalTo(std::size_t targetPage) {
    if (pages_.empty() || targetPage >= pages_.size()) {
        pageSlideOverlay_.cancel();
        pageSlideVisible_ = false;
        pageSlideGestureProgressBase_ = 0.0;
        return;
    }

    pageSlideOverlay_.settleTo(targetPage);
    currentPage_ = targetPage;
    currentPageIdentity_ = pages_[targetPage].appIdentity;
    lastPageNavigation_ = std::chrono::steady_clock::now();
    detector_.setNavigationContext(
        gesture::NavigationContext{pages_.size(), currentPage_});
    pageSlideVisible_ = false;
    pageSlideGestureProgressBase_ = 0.0;
}

void Runtime::completeVertical(const gesture::GestureUpdate& update) {
    if (!settings_.windowOverview || !update.command) {
        return;
    }
    if (*update.command != gesture::GestureCommand::ShowOverview &&
        *update.command != gesture::GestureCommand::ShowAppExpose) {
        return;
    }
    if (overviewVisible_ &&
        !overviewOpenedThisGesture_ &&
        overviewOverlay_.isCommitted()) {
        overviewOverlay_.cancel();
        overviewVisible_ = false;
        overviewOpenedThisGesture_ = false;
        overviewTrackingThisGesture_ = false;
        activeOverviewMode_.reset();
        return;
    }

    handleVerticalTracking(update);
    if (overviewVisible_) {
        overviewOverlay_.commit();
        overviewTrackingThisGesture_ = false;
    }
}

void Runtime::cancelCurrentGesture() {
    if (pageSlideVisible_) {
        const auto targetPage = gesture::pageSlideSettlePage(
            pageSlideOverlay_.pagePosition(),
            gesture::PageSlideSettleDirection::Nearest,
            pages_.size());
        settleHorizontalTo(targetPage);
    }
    if (overviewVisible_ && overviewTrackingThisGesture_) {
        if (overviewOpenedThisGesture_) {
            overviewOverlay_.cancel();
            overviewVisible_ = false;
            overviewOpenedThisGesture_ = false;
            activeOverviewMode_.reset();
        } else {
            overviewOverlay_.commit();
        }
        overviewTrackingThisGesture_ = false;
    }
}

void Runtime::onGestureUpdate(
    const gesture::ContactFrame&,
    const gesture::GestureUpdate& update) {

    if (update.phase == gesture::GesturePhase::Tracking) {
        if (update.axis == gesture::GestureAxis::Horizontal) {
            handleHorizontalTracking(update);
        } else if (update.axis == gesture::GestureAxis::Vertical) {
            handleVerticalTracking(update);
        }
    } else if (update.phase == gesture::GesturePhase::Completed) {
        if (update.axis == gesture::GestureAxis::Horizontal) {
            completeHorizontal(update);
        } else if (update.axis == gesture::GestureAxis::Vertical) {
            completeVertical(update);
        }
    } else if (update.phase == gesture::GesturePhase::Cancelled) {
        cancelCurrentGesture();
    }

    if (!diagnostic_ && !update.command &&
        update.phase != gesture::GesturePhase::Cancelled) {
        return;
    }

    std::string line =
        std::string("phase=") + phaseName(update.phase) +
        " axis=" + std::to_string(static_cast<unsigned>(update.axis)) +
        " contacts=" + std::to_string(static_cast<unsigned>(update.activeContacts)) +
        " dx=" + std::to_string(update.displacementXMm) +
        " dy=" + std::to_string(update.displacementYMm) +
        " page=" + std::to_string(update.pageProgress) +
        " overview=" + std::to_string(update.overviewProgress);
    if (update.command) {
        line += " command=";
        line += commandName(*update.command);
        line += " action=overlay";
    }
    if (update.phase == gesture::GesturePhase::Cancelled) {
        line += " cancel=";
        line += std::to_string(static_cast<unsigned>(update.cancelReason));
    }
    writeLine(line);
}

void Runtime::hideOverlays() {
    pageSlideOverlay_.hide();
    overviewOverlay_.hide();
    pageSlideVisible_ = false;
    overviewVisible_ = false;
    overviewOpenedThisGesture_ = false;
    overviewTrackingThisGesture_ = false;
    activeOverviewMode_.reset();
    activeOverviewIdentity_.clear();
}

LRESULT CALLBACK Runtime::hostProcedure(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {

    auto* runtime = reinterpret_cast<Runtime*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        runtime = reinterpret_cast<Runtime*>(create->lpCreateParams);
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(runtime));
    }
    return runtime
        ? runtime->handleHostMessage(window, message, wParam, lParam)
        : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Runtime::handleHostMessage(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {

    if (taskbarCreatedMessage_ != 0 && message == taskbarCreatedMessage_) {
        trayAdded_ = false;
        addTrayIcon();
        return 0;
    }

    switch (message) {
    case WM_INPUT:
        handleRawInput(lParam);
        return 0;
    case kTrayMessage: {
        const auto event = LOWORD(lParam);
        if (event == WM_CONTEXTMENU || event == WM_RBUTTONUP) {
            POINT point{};
            GetCursorPos(&point);
            showTrayMenu(point);
        } else if (event == WM_LBUTTONDBLCLK || event == NIN_SELECT) {
            openSettings();
        }
        return 0;
    }
    case kOpenSettingsMessage:
        openSettings();
        return 0;
    case WM_COMMAND:
        return 0;
    case WM_QUERYENDSESSION:
        gesture::agent::saveSettings(settings_);
        return TRUE;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        removeTrayIcon();
        host_ = nullptr;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

} // namespace

int WINAPI WinMain(
    HINSTANCE instance,
    HINSTANCE,
    PSTR,
    int) {

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult)) {
        MessageBoxW(
            nullptr,
            L"无法初始化 Windows 桌面组件。",
            L"四指手势",
            MB_ICONERROR | MB_OK);
        return 1;
    }

    bool background = false;
    bool diagnostic = false;
    bool explicitSettings = false;
    std::int64_t seconds = 0;
    std::optional<std::string> logPath;
    int argumentCount = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (arguments) {
        for (int index = 1; index < argumentCount; ++index) {
            const std::wstring_view argument(arguments[index]);
            if (argument == L"--background") {
                background = true;
            } else if (argument == L"--settings") {
                explicitSettings = true;
            } else if (argument == L"--diagnostic") {
                diagnostic = true;
            } else if (argument == L"--seconds" && index + 1 < argumentCount) {
                seconds = _wtoi64(arguments[++index]);
            } else if (argument == L"--log" && index + 1 < argumentCount) {
                const auto widePath = std::wstring(arguments[++index]);
                const auto required = WideCharToMultiByte(
                    CP_UTF8,
                    WC_ERR_INVALID_CHARS,
                    widePath.c_str(),
                    static_cast<int>(widePath.size()),
                    nullptr,
                    0,
                    nullptr,
                    nullptr);
                if (required > 0) {
                    std::string utf8(static_cast<std::size_t>(required), '\0');
                    WideCharToMultiByte(
                        CP_UTF8,
                        WC_ERR_INVALID_CHARS,
                        widePath.c_str(),
                        static_cast<int>(widePath.size()),
                        utf8.data(),
                        required,
                        nullptr,
                        nullptr);
                    logPath = std::move(utf8);
                }
            }
        }
        LocalFree(arguments);
    }

    auto mutex = CreateMutexW(nullptr, FALSE, kMutexName);
    const auto alreadyRunning =
        mutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS;
    if (alreadyRunning) {
        if (!background || explicitSettings) {
            if (const auto existing = FindWindowW(kHostClassName, nullptr)) {
                PostMessageW(existing, kOpenSettingsMessage, 0, 0);
            }
        }
        if (mutex) {
            CloseHandle(mutex);
        }
        CoUninitialize();
        return 0;
    }

    auto settings = gesture::agent::loadSettings();
    Runtime runtime(settings, diagnostic, std::move(logPath));
    if (!runtime.initialize(instance)) {
        MessageBoxW(
            nullptr,
            L"手势服务启动失败。请确认触摸板驱动正常工作，然后重试。",
            L"四指手势",
            MB_ICONERROR | MB_OK);
        if (mutex) {
            CloseHandle(mutex);
        }
        CoUninitialize();
        return 2;
    }

    if (!background || explicitSettings) {
        runtime.openSettings();
    }

    const auto result = runtime.run(seconds);
    runtime.shutdown();
    if (mutex) {
        CloseHandle(mutex);
    }
    CoUninitialize();
    return result;
}

