#include "gesture/agent/window_catalog.hpp"
#include "gesture/page_slide.hpp"

#include <Windows.h>
#include <windowsx.h>
#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr wchar_t kWindowClassName[] = L"GesturePagePreviewWindow";
constexpr UINT_PTR kAnimationTimer = 1;
constexpr UINT_PTR kAutoStartTimer = 2;
constexpr UINT_PTR kAutoCloseTimer = 3;
constexpr UINT_PTR kCaptureTimer = 4;
constexpr double kCommitThreshold = 0.18;
constexpr auto kSettleDuration = std::chrono::milliseconds(260);

struct PreviewState {
    HWND window{};
    RECT bounds{};
    std::vector<gesture::agent::AppPage> pages;
    std::size_t currentPage{};
    bool dragging{};
    bool animating{};
    POINT dragOrigin{};
    double progress{};
    double animationStartProgress{};
    double animationTargetProgress{};
    int pendingPageDelta{};
    std::chrono::steady_clock::time_point animationStart{};
    std::optional<HTHUMBNAIL> previousThumbnail;
    std::optional<HTHUMBNAIL> currentThumbnail;
    std::optional<HTHUMBNAIL> nextThumbnail;
    UINT autoCloseMs{};
    std::wstring capturePath;
};

double smoothStep(double value) noexcept {
    const auto bounded = std::clamp(value, 0.0, 1.0);
    return bounded * bounded * (3.0 - 2.0 * bounded);
}

void unregisterThumbnail(std::optional<HTHUMBNAIL>& thumbnail) noexcept {
    if (thumbnail) {
        DwmUnregisterThumbnail(*thumbnail);
        thumbnail.reset();
    }
}

void registerThumbnail(
    HWND destination,
    HWND source,
    std::optional<HTHUMBNAIL>& thumbnail) {

    unregisterThumbnail(thumbnail);
    if (!source || source == destination || !IsWindow(source)) {
        return;
    }

    HTHUMBNAIL handle = nullptr;
    if (SUCCEEDED(DwmRegisterThumbnail(destination, source, &handle))) {
        thumbnail = handle;
    }
}

std::optional<HWND> pageWindow(
    const PreviewState& state,
    int delta) noexcept {

    const auto signedIndex =
        static_cast<std::ptrdiff_t>(state.currentPage) + delta;
    if (signedIndex < 0 ||
        signedIndex >= static_cast<std::ptrdiff_t>(state.pages.size())) {
        return std::nullopt;
    }
    return state.pages[static_cast<std::size_t>(signedIndex)].representative.hwnd;
}

void rebuildThumbnails(PreviewState& state) noexcept {
    const auto previous = pageWindow(state, -1);
    const auto current = pageWindow(state, 0);
    const auto next = pageWindow(state, 1);
    registerThumbnail(
        state.window,
        previous ? *previous : nullptr,
        state.previousThumbnail);
    registerThumbnail(
        state.window,
        current ? *current : nullptr,
        state.currentThumbnail);
    registerThumbnail(
        state.window,
        next ? *next : nullptr,
        state.nextThumbnail);
}

void updateThumbnail(
    std::optional<HTHUMBNAIL> thumbnail,
    const gesture::Rect& destination) noexcept {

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
    DwmUpdateThumbnailProperties(*thumbnail, &properties);
}

void updateLayout(PreviewState& state) noexcept {
    const auto width = static_cast<double>(state.bounds.right - state.bounds.left);
    const auto height = static_cast<double>(state.bounds.bottom - state.bounds.top);
    const auto display = gesture::Rect{0.0, 0.0, width, height};
    const auto layout = gesture::computePageSlide(
        display,
        state.progress,
        state.currentPage > 0,
        state.currentPage + 1 < state.pages.size());
    updateThumbnail(state.previousThumbnail, layout.previous);
    updateThumbnail(state.currentThumbnail, layout.current);
    updateThumbnail(state.nextThumbnail, layout.next);
}

void beginSettle(PreviewState& state) {
    state.dragging = false;
    ReleaseCapture();
    state.animating = true;
    state.animationStart = std::chrono::steady_clock::now();
    state.animationStartProgress = state.progress;
    state.pendingPageDelta = 0;
    state.animationTargetProgress = 0.0;

    if (state.progress >= kCommitThreshold && state.currentPage > 0) {
        state.animationTargetProgress = 1.0;
        state.pendingPageDelta = -1;
    } else if (state.progress <= -kCommitThreshold &&
               state.currentPage + 1 < state.pages.size()) {
        state.animationTargetProgress = -1.0;
        state.pendingPageDelta = 1;
    }

    SetTimer(
        state.window,
        kAnimationTimer,
        8,
        nullptr);
}

void onAnimationTimer(PreviewState& state) {
    const auto elapsed = std::chrono::steady_clock::now() - state.animationStart;
    const auto value =
        static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()) /
        static_cast<double>(
            std::chrono::duration_cast<std::chrono::microseconds>(kSettleDuration).count());
    const auto eased = smoothStep(value);
    state.progress =
        state.animationStartProgress +
        (state.animationTargetProgress - state.animationStartProgress) * eased;
    updateLayout(state);

    if (value < 1.0) {
        return;
    }

    KillTimer(state.window, kAnimationTimer);
    state.animating = false;
    if (state.pendingPageDelta != 0) {
        const auto next =
            static_cast<std::ptrdiff_t>(state.currentPage) + state.pendingPageDelta;
        if (next >= 0 && next < static_cast<std::ptrdiff_t>(state.pages.size())) {
            state.currentPage = static_cast<std::size_t>(next);
        }
    }
    state.progress = 0.0;
    state.pendingPageDelta = 0;
    rebuildThumbnails(state);
    updateLayout(state);
}

void startAutoPreview(PreviewState& state) {
    SetTimer(state.window, kAutoCloseTimer, state.autoCloseMs, nullptr);
    if (!state.capturePath.empty()) {
        SetTimer(state.window, kCaptureTimer, 100, nullptr);
    }
    if (state.pages.size() < 2) {
        return;
    }
    state.progress = -0.45;
    updateLayout(state);
    beginSettle(state);
}

bool captureScreenToBmp(const std::wstring& path) {
    const auto x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const auto y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const auto width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const auto height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (width <= 0 || height <= 0) {
        return false;
    }

    const auto screen = GetDC(nullptr);
    if (!screen) {
        return false;
    }
    const auto memory = CreateCompatibleDC(screen);

    BITMAPINFO bitmapInfo{};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = width;
    bitmapInfo.bmiHeader.biHeight = -height;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;

    void* pixels = nullptr;
    const auto bitmap = CreateDIBSection(
        screen,
        &bitmapInfo,
        DIB_RGB_COLORS,
        &pixels,
        nullptr,
        0);
    if (!memory || !bitmap || !pixels) {
        if (bitmap) {
            DeleteObject(bitmap);
        }
        if (memory) {
            DeleteDC(memory);
        }
        ReleaseDC(nullptr, screen);
        return false;
    }

    const auto previous = SelectObject(memory, bitmap);
    const auto copied = BitBlt(
        memory,
        0,
        0,
        width,
        height,
        screen,
        x,
        y,
        SRCCOPY | CAPTUREBLT);
    SelectObject(memory, previous);
    if (!copied) {
        DeleteObject(bitmap);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return false;
    }

    const auto pixelBytes = static_cast<DWORD>(width) * static_cast<DWORD>(height) * 4U;
    BITMAPFILEHEADER fileHeader{};
    fileHeader.bfType = 0x4D42;
    fileHeader.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fileHeader.bfSize = fileHeader.bfOffBits + pixelBytes;
    bitmapInfo.bmiHeader.biSizeImage = pixelBytes;

    auto* file = _wfopen(path.c_str(), L"wb");
    if (!file) {
        DeleteObject(bitmap);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return false;
    }
    const auto wroteHeader =
        std::fwrite(&fileHeader, sizeof(fileHeader), 1, file) == 1 &&
        std::fwrite(&bitmapInfo.bmiHeader, sizeof(bitmapInfo.bmiHeader), 1, file) == 1;
    const auto wrotePixels = wroteHeader &&
        std::fwrite(pixels, pixelBytes, 1, file) == 1;
    std::fclose(file);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return wrotePixels;
}

LRESULT CALLBACK windowProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<PreviewState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (message) {
    case WM_NCCREATE: {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(
            hwnd,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return TRUE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN:
        if (state && !state->animating && !state->pages.empty()) {
            state->dragging = true;
            state->dragOrigin.x = GET_X_LPARAM(lParam);
            state->dragOrigin.y = GET_Y_LPARAM(lParam);
            SetCapture(hwnd);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (state && state->dragging) {
            const auto x = GET_X_LPARAM(lParam);
            const auto width =
                std::max<LONG>(1, state->bounds.right - state->bounds.left);
            state->progress =
                static_cast<double>(x - state->dragOrigin.x) /
                static_cast<double>(width);
            updateLayout(*state);
        }
        return 0;
    case WM_LBUTTONUP:
        if (state && state->dragging) {
            beginSettle(*state);
        }
        return 0;
    case WM_TIMER:
        if (state && wParam == kAnimationTimer) {
            onAnimationTimer(*state);
        } else if (state && wParam == kAutoStartTimer) {
            KillTimer(hwnd, kAutoStartTimer);
            startAutoPreview(*state);
        } else if (state && wParam == kCaptureTimer) {
            KillTimer(hwnd, kCaptureTimer);
            if (!captureScreenToBmp(state->capturePath)) {
                std::cerr << "Screen capture failed\n";
            }
        } else if (wParam == kAutoCloseTimer) {
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_DESTROY:
        if (state) {
            KillTimer(hwnd, kAnimationTimer);
            KillTimer(hwnd, kAutoStartTimer);
            KillTimer(hwnd, kAutoCloseTimer);
            KillTimer(hwnd, kCaptureTimer);
            unregisterThumbnail(state->previousThumbnail);
            unregisterThumbnail(state->currentThumbnail);
            unregisterThumbnail(state->nextThumbnail);
        }
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

} // namespace

int main() {
    const auto instance = GetModuleHandleW(nullptr);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult)) {
        std::cerr << "CoInitializeEx failed\n";
        return 1;
    }

    UINT autoCloseMs = 0;
    std::wstring capturePath;
    int argumentCount = 0;
    auto arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (arguments) {
        for (int i = 1; i < argumentCount; ++i) {
            if (std::wstring_view(arguments[i]) == L"--auto-close-ms") {
                autoCloseMs = 3000;
            } else if (std::wstring_view(arguments[i]) == L"--capture" &&
                       i + 1 < argumentCount) {
                capturePath = arguments[++i];
            }
        }
        LocalFree(arguments);
    }

    std::wstring error;
    const auto catalog = gesture::agent::captureWindowCatalog(error);
    if (!catalog) {
        std::cerr << "Window catalog failed\n";
        CoUninitialize();
        return 1;
    }

    auto pages = gesture::agent::buildAppPages(*catalog);
    if (pages.empty()) {
        std::cerr << "At least one maximized or fullscreen app page is required.\n";
        CoUninitialize();
        return 2;
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.hInstance = instance;
    windowClass.lpfnWndProc = windowProcedure;
    windowClass.lpszClassName = kWindowClassName;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    if (!RegisterClassExW(&windowClass)) {
        CoUninitialize();
        return 3;
    }

    PreviewState state{};
    state.bounds = catalog->targetMonitorWorkArea;
    state.pages = std::move(pages);
    state.autoCloseMs = autoCloseMs;
    state.capturePath = std::move(capturePath);
    if (const auto foregroundIndex = gesture::agent::findForegroundPageIndex(
            state.pages,
            GetForegroundWindow())) {
        state.currentPage = *foregroundIndex;
    }

    const auto width = state.bounds.right - state.bounds.left;
    const auto height = state.bounds.bottom - state.bounds.top;
    state.window = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kWindowClassName,
        L"Gesture Page Preview",
        WS_POPUP,
        state.bounds.left,
        state.bounds.top,
        width,
        height,
        nullptr,
        nullptr,
        instance,
        &state);
    if (!state.window) {
        CoUninitialize();
        return 4;
    }

    rebuildThumbnails(state);
    updateLayout(state);
    ShowWindow(state.window, SW_SHOW);
    SetForegroundWindow(state.window);
    SetFocus(state.window);

    std::cout << "Previewing " << state.currentPage + 1 << "/" << state.pages.size()
              << " pages. Drag left/right; Esc closes.\n";
    if (autoCloseMs != 0) {
        SetTimer(state.window, kAutoStartTimer, 200, nullptr);
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    CoUninitialize();
    return 0;
}

