#pragma once

#include "gesture/page_slide.hpp"

#include <cstddef>
#include <vector>

namespace gesture {

struct OverviewLayoutConfig {
    double margin{44.0};
    double titleHeight{64.0};
    double gap{20.0};
    double labelHeight{30.0};
    double minimumCardWidth{220.0};
    double maximumColumns{4.0};
};

struct OverviewCard {
    Rect frame{};
    Rect thumbnail{};
};

[[nodiscard]] std::vector<OverviewCard> computeOverviewLayout(
    const Rect& display,
    const std::vector<Rect>& sourceBounds,
    OverviewLayoutConfig config = {});

} // namespace gesture
