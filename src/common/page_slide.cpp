#include "gesture/page_slide.hpp"

#include <algorithm>

namespace gesture {

PageSlideLayout computePageSlide(
    const Rect& display,
    double progress,
    bool previousAvailable,
    bool nextAvailable,
    PageSlideConfig config) {

    const auto boundedRubberBand = std::clamp(config.rubberBandFactor, 0.0, 1.0);
    auto effectiveProgress = progress;
    auto rubberBanding = false;

    if (!previousAvailable && effectiveProgress > 0.0) {
        effectiveProgress *= boundedRubberBand;
        rubberBanding = true;
    }
    if (!nextAvailable && effectiveProgress < 0.0) {
        effectiveProgress *= boundedRubberBand;
        rubberBanding = true;
    }

    const auto offset = effectiveProgress * display.width;
    PageSlideLayout layout{};
    layout.previous = Rect{display.x + offset - display.width, display.y, display.width, display.height};
    layout.current = Rect{display.x + offset, display.y, display.width, display.height};
    layout.next = Rect{display.x + offset + display.width, display.y, display.width, display.height};
    layout.effectiveProgress = effectiveProgress;
    layout.previousAvailable = previousAvailable;
    layout.nextAvailable = nextAvailable;
    layout.rubberBanding = rubberBanding;
    return layout;
}

} // namespace gesture

