#include "gesture/page_slide.hpp"

#include <algorithm>
#include <cmath>

namespace gesture {

Rect fitRectInside(const Rect& source, const Rect& destination) {
    if (source.width <= 0.0 || source.height <= 0.0 ||
        destination.width <= 0.0 || destination.height <= 0.0) {
        return destination;
    }
    const auto scale = std::min(
        destination.width / source.width,
        destination.height / source.height);
    const auto width = source.width * scale;
    const auto height = source.height * scale;
    return Rect{
        destination.x + (destination.width - width) * 0.5,
        destination.y + (destination.height - height) * 0.5,
        width,
        height};
}

double pageSlideVisiblePage(
    std::size_t anchorPage,
    double progress) noexcept {
    return static_cast<double>(anchorPage) - progress;
}

std::size_t pageSlideSettlePage(
    double visiblePage,
    PageSlideSettleDirection direction,
    std::size_t pageCount) noexcept {

    if (pageCount == 0) {
        return 0;
    }

    const auto lastPage = pageCount - 1;
    const auto maximum = static_cast<double>(lastPage);
    auto position = std::clamp(visiblePage, 0.0, maximum);
    if (std::isnan(position)) {
        return 0;
    }

    switch (direction) {
    case PageSlideSettleDirection::Next:
        if (position >= maximum) {
            return lastPage;
        }
        return std::min(
            lastPage,
            static_cast<std::size_t>(std::floor(position)) + 1);
    case PageSlideSettleDirection::Previous:
        if (position <= 0.0) {
            return 0;
        }
        return std::min(
            lastPage,
            static_cast<std::size_t>(std::ceil(position) - 1.0));
    case PageSlideSettleDirection::Nearest:
    default:
        return std::min(
            lastPage,
            static_cast<std::size_t>(std::lround(position)));
    }
}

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

