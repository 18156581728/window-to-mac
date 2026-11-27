#include "gesture/agent/overlays.hpp"

#include "gesture/page_slide.hpp"
#include "gesture/overview_layout.hpp"

#include <Windows.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace gesture::agent {
namespace {

constexpr wchar_t kPageSlideClass[] = L"GesturePageSlideOverlay";
constexpr wchar_t kOverviewClass[] = L"GestureWindowOverviewOverlay";
constexpr UINT_PTR kAnimationTimer = 1;

double smoothStep(double value) noexcept {
    const auto bounded = std::clamp(value, 0.0, 1.0);
    return bounded * bounded * (3.0 - 2.0 * bounded);
}

double animationProgress(
    std::chrono::steady_clock::time_point start,
    std::chrono::milliseconds duration) noexcept {

    const auto elapsed = std::chrono::steady_clock::now() - start;
    return std::clamp(
        static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()) /
            static_cast<double>(
                std::chrono::duration_cast<std::chrono::microseconds>(duration).count()),
        0.0,
        1.0);
}

void activateWindow(HWND window) noexcept {
    if (!window || !IsWindow(window)) {
        return;
    }

    if (IsIconic(window)) {
        ShowWindowAsync(window, SW_RESTORE);
    } else {
        ShowWindowAsync(window, SW_SHOW);
    }

    const auto foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    const auto targetThread = GetWindowThreadProcessId(window, nullptr);
    const auto currentThread = GetCurrentThreadId();
    const auto attachCurrent =
        currentThread != targetThread && targetThread != 0;
    const auto attachForeground =
        foregroundThread != currentThread && foregroundThread != 0 &&
        foregroundThread != targetThread;

    if (attachForeground) {
        AttachThreadInput(currentThread, foregroundThread, TRUE);
    }
    if (attachCurrent) {
        AttachThreadInput(currentThread, targetThread, TRUE);
    }
    BringWindowToTop(window);
    SetForegroundWindow(window);
    if (attachCurrent) {
        AttachThreadInput(currentThread, targetThread, FALSE);
    }
    if (attachForeground) {
        AttachThreadInput(currentThread, foregroundThread, FALSE);
    }
}

std::wstring windowDisplayName(const WindowRecord& window) {
    auto name = window.executablePath;
    if (!name.empty()) {
        const auto slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            name.erase(0, slash + 1);
        }
        const auto extension = name.find_last_of(L'.');
        if (extension != std::wstring::npos) {
            name.erase(extension);
        }
    }
    if (name.empty()) {
        name = window.appIdentity;
    }
    if (name.empty()) {
        name = L"Window";
    }
    return name;
}

gesture::Rect localWindowRect(const WindowRecord& window, const RECT& monitor) {
    auto bounds = window.frameBounds;
    if (window.minimized ||
        bounds.right - bounds.left < 16 ||
        bounds.bottom - bounds.top < 16) {
        bounds = RECT{monitor.left, monitor.top, monitor.right, monitor.bottom};
    }
    return gesture::Rect{
        static_cast<double>(bounds.left - monitor.left),
        static_cast<double>(bounds.top - monitor.top),
        static_cast<double>(std::max<LONG>(1, bounds.right - bounds.left)),
        static_cast<double>(std::max<LONG>(1, bounds.bottom - bounds.top))};
}

gesture::Rect thumbnailDestination(
    const gesture::Rect& page,
    const WindowRecord& sourceWindow) {

    const auto source = gesture::Rect{
        0.0,
        0.0,
        static_cast<double>(sourceWindow.frameBounds.right - sourceWindow.frameBounds.left),
        static_cast<double>(sourceWindow.frameBounds.bottom - sourceWindow.frameBounds.top)};
    return gesture::fitRectInside(source, page);
}

void registerWindowClass(
    const wchar_t* className,
    WNDPROC procedure,
    HINSTANCE instance) {

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.hInstance = instance;
    windowClass.lpfnWndProc = procedure;
    windowClass.lpszClassName = className;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = nullptr;
    if (!RegisterClassExW(&windowClass) &&
        GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return;
    }
}

void fillBackground(HDC device, const RECT& bounds) {
    auto brush = CreateSolidBrush(RGB(18, 20, 24));
    FillRect(device, &bounds, brush);
    DeleteObject(brush);
}

void drawOverviewCard(
    HDC device,
    const gesture::OverviewCard& card,
    const std::wstring& label,
    bool selected) {

    HBRUSH background = CreateSolidBrush(
        selected ? RGB(54, 58, 66) : RGB(31, 34, 40));
    HPEN border = CreatePen(
        PS_SOLID,
        selected ? 2 : 1,
        selected ? RGB(92, 164, 255) : RGB(63, 68, 78));
    const auto previousBrush = SelectObject(device, background);
    const auto previousPen = SelectObject(device, border);
    RoundRect(
        device,
        static_cast<int>(card.frame.x),
        static_cast<int>(card.frame.y),
        static_cast<int>(card.frame.x + card.frame.width),
        static_cast<int>(card.frame.y + card.frame.height),
        14,
        14);
    SelectObject(device, previousBrush);
    SelectObject(device, previousPen);
    DeleteObject(background);
    DeleteObject(border);

    RECT labelBounds{
        static_cast<LONG>(card.thumbnail.x),
        static_cast<LONG>(card.thumbnail.y + card.thumbnail.height + 4.0),
        static_cast<LONG>(card.thumbnail.x + card.thumbnail.width),
        static_cast<LONG>(card.frame.y + card.frame.height - 4.0)};
    SetBkMode(device, TRANSPARENT);
    SetTextColor(device, selected ? RGB(235, 242, 255) : RGB(214, 219, 227));
    auto font = CreateFontW(
        -18,
        0,
        0,
        0,
        FW_NORMAL,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE,
        L"Segoe UI");
    const auto previousFont = SelectObject(device, font);
    DrawTextW(
        device,
        label.c_str(),
        static_cast<int>(label.size()),
        &labelBounds,
        DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(device, previousFont);
    DeleteObject(font);
}

LRESULT CALLBACK pageSlideProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK overviewProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

} // namespace

struct PageSlideOverlay::Impl {
    HWND window{};
    RECT bounds{};
    std::vector<AppPage> pages;
    std::size_t currentPage{};
    HTHUMBNAIL previousThumbnail{};
    HTHUMBNAIL currentThumbnail{};
    HTHUMBNAIL nextThumbnail{};
    double progress{};
    double targetProgress{};
    double animationStartProgress{};
    double animationTargetProgress{};
    bool animating{};
    bool timerRunning{};
    bool closePending{};
    bool active{};
    std::chrono::steady_clock::time_point animationStart{};

    void unregisterThumbnails() noexcept {
        if (previousThumbnail) {
            DwmUnregisterThumbnail(previousThumbnail);
            previousThumbnail = nullptr;
        }
        if (currentThumbnail) {
            DwmUnregisterThumbnail(currentThumbnail);
            currentThumbnail = nullptr;
        }
        if (nextThumbnail) {
            DwmUnregisterThumbnail(nextThumbnail);
            nextThumbnail = nullptr;
        }
    }

    void registerThumbnail(HWND source, HTHUMBNAIL& destination) noexcept {
        if (!window || !source || !IsWindow(source) || source == window) {
            return;
        }
        DwmRegisterThumbnail(window, source, &destination);
    }

    [[nodiscard]] bool thumbnailSourcesMatch(
        const std::vector<AppPage>& candidate) const noexcept {

        const auto sameSourceAt = [&](std::size_t index) {
            const auto hadSource = index < pages.size();
            const auto hasSource = index < candidate.size();
            if (hadSource != hasSource) {
                return false;
            }
            return !hadSource ||
                pages[index].representative.hwnd ==
                    candidate[index].representative.hwnd;
        };

        return (currentPage == 0 || sameSourceAt(currentPage - 1)) &&
            sameSourceAt(currentPage) &&
            sameSourceAt(currentPage + 1);
    }

    void rebuildThumbnails() noexcept {
        unregisterThumbnails();
        if (currentPage > 0) {
            registerThumbnail(pages[currentPage - 1].representative.hwnd, previousThumbnail);
        }
        if (currentPage < pages.size()) {
            registerThumbnail(pages[currentPage].representative.hwnd, currentThumbnail);
        }
        if (currentPage + 1 < pages.size()) {
            registerThumbnail(pages[currentPage + 1].representative.hwnd, nextThumbnail);
        }
    }

    static void updateThumbnail(HTHUMBNAIL thumbnail, const gesture::Rect& destination) noexcept {
        if (!thumbnail) {
            return;
        }
        DWM_THUMBNAIL_PROPERTIES properties{};
        properties.dwFlags =
            DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
        properties.rcDestination = RECT{
            static_cast<LONG>(std::lround(destination.x)),
            static_cast<LONG>(std::lround(destination.y)),
            static_cast<LONG>(std::lround(destination.x + destination.width)),
            static_cast<LONG>(std::lround(destination.y + destination.height))};
        properties.fVisible = TRUE;
        properties.opacity = 255;
        DwmUpdateThumbnailProperties(thumbnail, &properties);
    }

    void updateLayout() noexcept {
        if (!window) {
            return;
        }
        const auto display = gesture::Rect{
            0.0,
            0.0,
            static_cast<double>(bounds.right - bounds.left),
            static_cast<double>(bounds.bottom - bounds.top)};
        const auto layout = gesture::computePageSlide(
            display,
            progress,
            currentPage > 0,
            currentPage + 1 < pages.size());
        if (currentPage > 0) {
            updateThumbnail(
                previousThumbnail,
                thumbnailDestination(
                    layout.previous,
                    pages[currentPage - 1].representative));
        }
        updateThumbnail(
            currentThumbnail,
            thumbnailDestination(layout.current, pages[currentPage].representative));
        if (currentPage + 1 < pages.size()) {
            updateThumbnail(
                nextThumbnail,
                thumbnailDestination(
                    layout.next,
                    pages[currentPage + 1].representative));
        }
        InvalidateRect(window, nullptr, FALSE);
    }

    void hide() noexcept {
        KillTimer(window, kAnimationTimer);
        animating = false;
        timerRunning = false;
        closePending = false;
        active = false;
        if (window) {
            ShowWindow(window, SW_HIDE);
        }
        unregisterThumbnails();
        pages.clear();
        progress = 0.0;
        targetProgress = 0.0;
        animationStartProgress = 0.0;
        animationTargetProgress = 0.0;
    }

    void destroy() noexcept {
        hide();
        if (window) {
            DestroyWindow(window);
            window = nullptr;
        }
    }

    void beginAnimation(double target) noexcept {
        if (!window) {
            return;
        }
        KillTimer(window, kAnimationTimer);
        animating = true;
        timerRunning = true;
        closePending = false;
        animationStart = std::chrono::steady_clock::now();
        animationStartProgress = progress;
        animationTargetProgress = target;
        SetTimer(window, kAnimationTimer, 8, nullptr);
    }

    void onAnimationTimer() noexcept {
        if (!window) {
            return;
        }
        if (closePending) {
            closePending = false;
            KillTimer(window, kAnimationTimer);
            timerRunning = false;
            hide();
            return;
        }
        if (!animating) {
            return;
        }

        const auto raw = animationProgress(
            animationStart,
            std::chrono::milliseconds(220));
        const auto eased = smoothStep(raw);
        progress =
            animationStartProgress +
            (animationTargetProgress - animationStartProgress) * eased;
        updateLayout();
        if (raw < 1.0) {
            return;
        }

        progress = animationTargetProgress;
        updateLayout();
        UpdateWindow(window);
        animating = false;
        closePending = true;
    }
};

namespace {

LRESULT CALLBACK pageSlideProcedure(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {

    auto* state = reinterpret_cast<PageSlideOverlay::Impl*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    switch (message) {
    case WM_NCCREATE: {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return TRUE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto device = BeginPaint(window, &paint);
        RECT bounds{};
        GetClientRect(window, &bounds);
        fillBackground(device, bounds);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_TIMER:
        if (state && wParam == kAnimationTimer) {
            state->onAnimationTimer();
        }
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

} // namespace

PageSlideOverlay::PageSlideOverlay() : impl_(std::make_unique<Impl>()) {}
PageSlideOverlay::~PageSlideOverlay() {
    impl_->destroy();
}

bool PageSlideOverlay::begin(
    const WindowCatalogSnapshot& snapshot,
    const std::vector<AppPage>& pages,
    std::size_t currentPage) {

    if (pages.empty() || currentPage >= pages.size()) {
        impl_->hide();
        return false;
    }

    const auto resumeDisplay =
        impl_->window &&
        !impl_->pages.empty() &&
        impl_->currentPage < pages.size();
    const auto thumbnailsMatch = resumeDisplay &&
        impl_->thumbnailSourcesMatch(pages);
    const auto previousBounds = impl_->bounds;
    impl_->bounds = snapshot.targetMonitorWorkArea;
    impl_->pages = pages;
    if (!resumeDisplay) {
        impl_->currentPage = currentPage;
        impl_->progress = 0.0;
    }
    impl_->targetProgress = impl_->progress;
    impl_->animating = false;
    impl_->timerRunning = false;
    impl_->closePending = false;
    KillTimer(impl_->window, kAnimationTimer);

    if (!impl_->window) {
        const auto instance = GetModuleHandleW(nullptr);
        registerWindowClass(kPageSlideClass, pageSlideProcedure, instance);
        impl_->window = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
            kPageSlideClass,
            L"Page Slide",
            WS_POPUP,
            impl_->bounds.left,
            impl_->bounds.top,
            impl_->bounds.right - impl_->bounds.left,
            impl_->bounds.bottom - impl_->bounds.top,
            nullptr,
            nullptr,
            instance,
            impl_.get());
        if (!impl_->window) {
            return false;
        }
    }

    SetLayeredWindowAttributes(impl_->window, 0, 255, LWA_ALPHA);
    if (!resumeDisplay || !thumbnailsMatch) {
        impl_->rebuildThumbnails();
    }
    impl_->updateLayout();
    ShowWindow(impl_->window, SW_SHOWNOACTIVATE);
    impl_->active = true;
    if (!resumeDisplay ||
        impl_->bounds.left != previousBounds.left ||
        impl_->bounds.top != previousBounds.top ||
        impl_->bounds.right != previousBounds.right ||
        impl_->bounds.bottom != previousBounds.bottom) {
        SetWindowPos(
            impl_->window,
            HWND_TOPMOST,
            impl_->bounds.left,
            impl_->bounds.top,
            impl_->bounds.right - impl_->bounds.left,
            impl_->bounds.bottom - impl_->bounds.top,
            SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    return true;
}

bool PageSlideOverlay::isVisible() const noexcept {
    return impl_->active && impl_->window;
}

double PageSlideOverlay::progress() const noexcept {
    return impl_->progress;
}

double PageSlideOverlay::pagePosition() const noexcept {
    return gesture::pageSlideVisiblePage(
        impl_->currentPage,
        impl_->progress);
}

void PageSlideOverlay::update(double progress) {
    if (!impl_->window) {
        return;
    }
    KillTimer(impl_->window, kAnimationTimer);
    impl_->animating = false;
    impl_->timerRunning = false;
    impl_->closePending = false;
    const auto bounded = std::clamp(progress, -1.0, 1.0);
    if (std::abs(bounded - impl_->progress) < 0.0005) {
        return;
    }
    impl_->progress = bounded;
    impl_->targetProgress = impl_->progress;
    impl_->updateLayout();
}

void PageSlideOverlay::settleTo(
    std::size_t targetPage,
    bool activateTarget) {

    if (!impl_->window || targetPage >= impl_->pages.size()) {
        return;
    }
    if (activateTarget) {
        activateWindow(impl_->pages[targetPage].representative.hwnd);
    }
    const auto target = std::clamp(
        static_cast<double>(impl_->currentPage) -
            static_cast<double>(targetPage),
        -1.0,
        1.0);
    impl_->beginAnimation(target);
}

void PageSlideOverlay::cancel() {
    if (!impl_->window) {
        return;
    }
    impl_->beginAnimation(0.0);
}

void PageSlideOverlay::hide() {
    impl_->hide();
}

struct WindowOverviewOverlay::Impl {
    HWND window{};
    RECT monitor{};
    std::vector<WindowRecord> windows;
    std::vector<HTHUMBNAIL> thumbnails;
    std::vector<gesture::OverviewCard> cards;
    OverviewMode mode{OverviewMode::AllWindows};
    double reveal{};
    double targetReveal{};
    double animationStartValue{};
    double animationTargetValue{};
    double lastReveal{-1.0};
    bool closeOnEnd{};
    bool animating{};
    bool timerRunning{};
    bool committed{};
    bool active{};
    bool layoutDirty{};
    std::chrono::steady_clock::time_point animationStart{};

    void unregisterThumbnails() noexcept {
        for (const auto thumbnail : thumbnails) {
            if (thumbnail) {
                DwmUnregisterThumbnail(thumbnail);
            }
        }
        thumbnails.clear();
    }

    void hide() noexcept {
        KillTimer(window, kAnimationTimer);
        animating = false;
        timerRunning = false;
        closeOnEnd = false;
        committed = false;
        active = false;
        if (window) {
            ShowWindow(window, SW_HIDE);
        }
        unregisterThumbnails();
        windows.clear();
        cards.clear();
        reveal = 0.0;
        targetReveal = 0.0;
        lastReveal = -1.0;
        layoutDirty = false;
    }

    void destroy() noexcept {
        hide();
        if (window) {
            DestroyWindow(window);
            window = nullptr;
        }
    }

    void updateThumbnails() noexcept {
        if (!window || cards.size() != windows.size()) {
            return;
        }
        for (std::size_t index = 0; index < windows.size(); ++index) {
            const auto target = cards[index].thumbnail;
            const auto thumbnail = thumbnails[index];
            if (!thumbnail) {
                continue;
            }
            DWM_THUMBNAIL_PROPERTIES properties{};
            properties.dwFlags =
                DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
            properties.rcDestination = RECT{
                static_cast<LONG>(std::lround(target.x)),
                static_cast<LONG>(std::lround(target.y)),
                static_cast<LONG>(std::lround(target.x + target.width)),
                static_cast<LONG>(std::lround(target.y + target.height))};
            properties.fVisible = TRUE;
            properties.opacity = 255;
            DwmUpdateThumbnailProperties(thumbnail, &properties);
        }
    }

    void applyReveal() noexcept {
        if (!window) {
            return;
        }
        const auto bounded = std::clamp(reveal, 0.0, 1.0);
        const auto alphaChanged =
            lastReveal < 0.0 || std::abs(bounded - lastReveal) > 0.0005;
        if (!alphaChanged && !layoutDirty) {
            return;
        }
        lastReveal = bounded;
        SetLayeredWindowAttributes(
            window,
            0,
            bounded <= 0.0
                ? static_cast<BYTE>(0)
                : static_cast<BYTE>(55.0 + bounded * 200.0),
            LWA_ALPHA);
        if (layoutDirty) {
            updateThumbnails();
            layoutDirty = false;
        }
        InvalidateRect(window, nullptr, FALSE);
    }

    void beginAnimation(double target, bool close) noexcept {
        if (!window) {
            return;
        }
        KillTimer(window, kAnimationTimer);
        animating = true;
        timerRunning = true;
        targetReveal = target;
        closeOnEnd = close;
        animationStart = std::chrono::steady_clock::now();
        animationStartValue = reveal;
        animationTargetValue = target;
        SetTimer(window, kAnimationTimer, 8, nullptr);
    }

    void onAnimationTimer() noexcept {
        if (!window) {
            return;
        }
        if (!animating) {
            return;
        }

        const auto raw = animationProgress(
            animationStart,
            std::chrono::milliseconds(180));
        const auto eased = smoothStep(raw);
        reveal =
            animationStartValue +
            (animationTargetValue - animationStartValue) * eased;
        applyReveal();
        if (raw < 1.0) {
            return;
        }

        KillTimer(window, kAnimationTimer);
        animating = false;
        timerRunning = false;
        if (closeOnEnd) {
            hide();
            return;
        }
        if (!committed) {
            committed = true;
            SetForegroundWindow(window);
            SetFocus(window);
        }
    }

    void paint() noexcept {
        PAINTSTRUCT paintState{};
        const auto device = BeginPaint(window, &paintState);
        RECT bounds{};
        GetClientRect(window, &bounds);
        fillBackground(device, bounds);

        SetBkMode(device, TRANSPARENT);
        SetTextColor(device, RGB(244, 247, 252));
        auto titleFont = CreateFontW(
            -30,
            0,
            0,
            0,
            FW_SEMIBOLD,
            FALSE,
            FALSE,
            FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe UI");
        const auto previousFont = SelectObject(device, titleFont);
        RECT title{
            48,
            18,
            bounds.right - 48,
            62};
        const auto titleText =
            mode == OverviewMode::AllWindows ? L"窗口总览" : L"当前应用窗口";
        DrawTextW(
            device,
            titleText,
            -1,
            &title,
            DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SelectObject(device, previousFont);
        DeleteObject(titleFont);

        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(window, &cursor);
        std::size_t selected = windows.size();
        for (std::size_t index = 0; index < cards.size(); ++index) {
            RECT hit{
                static_cast<LONG>(cards[index].frame.x),
                static_cast<LONG>(cards[index].frame.y),
                static_cast<LONG>(cards[index].frame.x + cards[index].frame.width),
                static_cast<LONG>(cards[index].frame.y + cards[index].frame.height)};
            if (PtInRect(&hit, cursor) && reveal >= 0.80) {
                selected = index;
            }
        }
        for (std::size_t index = 0; index < cards.size() && index < windows.size(); ++index) {
            drawOverviewCard(
                device,
                cards[index],
                windowDisplayName(windows[index]),
                selected == index);
        }
        EndPaint(window, &paintState);
    }

    void onClick(int x, int y) noexcept {
        if (reveal < 0.80) {
            return;
        }
        POINT point{x, y};
        for (std::size_t index = 0; index < cards.size() && index < windows.size(); ++index) {
            RECT hit{
                static_cast<LONG>(cards[index].frame.x),
                static_cast<LONG>(cards[index].frame.y),
                static_cast<LONG>(cards[index].frame.x + cards[index].frame.width),
                static_cast<LONG>(cards[index].frame.y + cards[index].frame.height)};
            if (PtInRect(&hit, point)) {
                const auto target = windows[index].hwnd;
                hide();
                activateWindow(target);
                return;
            }
        }
        hide();
    }
};

namespace {

LRESULT CALLBACK overviewProcedure(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam) {

    auto* state = reinterpret_cast<WindowOverviewOverlay::Impl*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    switch (message) {
    case WM_NCCREATE: {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return TRUE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        if (state) {
            state->paint();
        }
        return 0;
    case WM_TIMER:
        if (state && wParam == kAnimationTimer) {
            state->onAnimationTimer();
        }
        return 0;
    case WM_KEYDOWN:
        if (state && wParam == VK_ESCAPE) {
            state->hide();
        }
        return 0;
    case WM_LBUTTONUP:
        if (state) {
            state->onClick(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        }
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

} // namespace

WindowOverviewOverlay::WindowOverviewOverlay() : impl_(std::make_unique<Impl>()) {}
WindowOverviewOverlay::~WindowOverviewOverlay() {
    impl_->destroy();
}

bool WindowOverviewOverlay::begin(
    const WindowCatalogSnapshot& snapshot,
    OverviewMode mode,
    const std::wstring& appIdentity,
    double progress) {

    impl_->hide();
    impl_->monitor = snapshot.targetMonitorWorkArea;
    impl_->mode = mode;
    for (const auto& window : snapshot.windows) {
        if (!isTargetMonitorWindow(window, snapshot.targetMonitor)) {
            continue;
        }
        if (mode == OverviewMode::CurrentApp &&
            !appIdentity.empty() &&
            window.appIdentity != appIdentity) {
            continue;
        }
        impl_->windows.push_back(window);
        if (impl_->windows.size() >= 16) {
            break;
        }
    }
    if (impl_->windows.empty()) {
        return false;
    }

    std::vector<gesture::Rect> sources;
    sources.reserve(impl_->windows.size());
    for (const auto& window : impl_->windows) {
        sources.push_back(localWindowRect(window, impl_->monitor));
    }
    const auto width = impl_->monitor.right - impl_->monitor.left;
    const auto height = impl_->monitor.bottom - impl_->monitor.top;
    impl_->cards = gesture::computeOverviewLayout(
        gesture::Rect{0.0, 0.0, static_cast<double>(width), static_cast<double>(height)},
        sources);
    impl_->thumbnails.resize(impl_->windows.size());

    const auto instance = GetModuleHandleW(nullptr);
    registerWindowClass(kOverviewClass, overviewProcedure, instance);
    if (!impl_->window) {
        impl_->window = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED,
            kOverviewClass,
            L"Window Overview",
            WS_POPUP,
            impl_->monitor.left,
            impl_->monitor.top,
            width,
            height,
            nullptr,
            nullptr,
            instance,
            impl_.get());
        if (!impl_->window) {
            impl_->windows.clear();
            return false;
        }
    }

    for (std::size_t index = 0; index < impl_->windows.size(); ++index) {
        DwmRegisterThumbnail(
            impl_->window,
            impl_->windows[index].hwnd,
            &impl_->thumbnails[index]);
    }
    impl_->targetReveal = std::clamp(std::abs(progress), 0.0, 1.0);
    impl_->reveal = impl_->targetReveal;
    impl_->lastReveal = -1.0;
    impl_->layoutDirty = true;
    SetLayeredWindowAttributes(impl_->window, 0, 0, LWA_ALPHA);
    ShowWindow(impl_->window, SW_SHOWNOACTIVATE);
    SetWindowPos(
        impl_->window,
        HWND_TOPMOST,
        impl_->monitor.left,
        impl_->monitor.top,
        width,
        height,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
    impl_->active = true;
    impl_->applyReveal();
    return true;
}

void WindowOverviewOverlay::setReveal(double progress) {
    if (!impl_->window) {
        return;
    }
    if (impl_->animating) {
        const auto raw = animationProgress(
            impl_->animationStart,
            std::chrono::milliseconds(180));
        impl_->reveal =
            impl_->animationStartValue +
            (impl_->animationTargetValue - impl_->animationStartValue) *
                smoothStep(raw);
    }
    KillTimer(impl_->window, kAnimationTimer);
    impl_->animating = false;
    impl_->timerRunning = false;
    impl_->closeOnEnd = false;
    impl_->targetReveal = std::clamp(std::abs(progress), 0.0, 1.0);
    impl_->reveal = impl_->targetReveal;
    impl_->applyReveal();
}

void WindowOverviewOverlay::commit() {
    if (!impl_->window) {
        return;
    }
    impl_->beginAnimation(1.0, false);
}

void WindowOverviewOverlay::cancel() {
    if (!impl_->window) {
        return;
    }
    impl_->beginAnimation(0.0, true);
}

void WindowOverviewOverlay::hide() {
    impl_->hide();
}

bool WindowOverviewOverlay::isVisible() const noexcept {
    return impl_->active && impl_->window;
}

bool WindowOverviewOverlay::isCommitted() const noexcept {
    return impl_->active && impl_->window && impl_->committed;
}

} // namespace gesture::agent
