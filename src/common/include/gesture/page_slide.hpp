#pragma once

#include <cstddef>

namespace gesture {

struct Rect {
    double x{};
    double y{};
    double width{};
    double height{};
};

struct PageSlideConfig {
    double rubberBandFactor{0.30};
};

struct PageSlideLayout {
    Rect previous{};
    Rect current{};
    Rect next{};
    double effectiveProgress{};
    bool previousAvailable{};
    bool nextAvailable{};
    bool rubberBanding{};
};

enum class PageSlideSettleDirection {
    Nearest,
    Next,
    Previous
};

[[nodiscard]] Rect fitRectInside(
    const Rect& source,
    const Rect& destination);

[[nodiscard]] double pageSlideVisiblePage(
    std::size_t anchorPage,
    double progress) noexcept;

[[nodiscard]] std::size_t pageSlideSettlePage(
    double visiblePage,
    PageSlideSettleDirection direction,
    std::size_t pageCount) noexcept;

[[nodiscard]] PageSlideLayout computePageSlide(
    const Rect& display,
    double progress,
    bool previousAvailable,
    bool nextAvailable,
    PageSlideConfig config = {});

} // namespace gesture

