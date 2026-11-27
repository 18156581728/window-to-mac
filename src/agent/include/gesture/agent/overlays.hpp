#pragma once

#include "gesture/agent/window_catalog.hpp"

#include <memory>
#include <string>
#include <vector>

namespace gesture::agent {

class PageSlideOverlay {
public:
    struct Impl;

    PageSlideOverlay();
    ~PageSlideOverlay();

    PageSlideOverlay(const PageSlideOverlay&) = delete;
    PageSlideOverlay& operator=(const PageSlideOverlay&) = delete;

    [[nodiscard]] bool begin(
        const WindowCatalogSnapshot& snapshot,
        const std::vector<AppPage>& pages,
        std::size_t currentPage);
    [[nodiscard]] bool isVisible() const noexcept;
    [[nodiscard]] double progress() const noexcept;
    [[nodiscard]] double pagePosition() const noexcept;
    void update(double progress);
    void settleTo(std::size_t targetPage, bool activateTarget = true);
    void cancel();
    void hide();

private:
    std::unique_ptr<Impl> impl_;
};

enum class OverviewMode {
    AllWindows,
    CurrentApp
};

class WindowOverviewOverlay {
public:
    struct Impl;

    WindowOverviewOverlay();
    ~WindowOverviewOverlay();

    WindowOverviewOverlay(const WindowOverviewOverlay&) = delete;
    WindowOverviewOverlay& operator=(const WindowOverviewOverlay&) = delete;

    [[nodiscard]] bool begin(
        const WindowCatalogSnapshot& snapshot,
        OverviewMode mode,
        const std::wstring& appIdentity,
        double progress);
    void setReveal(double progress);
    void commit();
    void cancel();
    void hide();
    [[nodiscard]] bool isVisible() const noexcept;
    [[nodiscard]] bool isCommitted() const noexcept;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace gesture::agent
