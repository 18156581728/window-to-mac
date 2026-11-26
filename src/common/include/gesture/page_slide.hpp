#pragma once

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

[[nodiscard]] PageSlideLayout computePageSlide(
    const Rect& display,
    double progress,
    bool previousAvailable,
    bool nextAvailable,
    PageSlideConfig config = {});

} // namespace gesture

