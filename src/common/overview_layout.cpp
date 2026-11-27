#include "gesture/overview_layout.hpp"

#include <algorithm>
#include <cmath>

namespace gesture {
namespace {

double fitScale(const Rect& source, const Rect& target) {
    if (source.width <= 0.0 || source.height <= 0.0 ||
        target.width <= 0.0 || target.height <= 0.0) {
        return 1.0;
    }
    return std::min(target.width / source.width, target.height / source.height);
}

Rect centeredFit(const Rect& source, const Rect& cell, double labelHeight) {
    const auto availableHeight = std::max(1.0, cell.height - labelHeight);
    const auto scale = fitScale(source, Rect{0.0, 0.0, cell.width, availableHeight});
    const auto width = std::max(1.0, source.width * scale);
    const auto height = std::max(1.0, source.height * scale);
    return Rect{
        cell.x + (cell.width - width) * 0.5,
        cell.y + (availableHeight - height) * 0.5,
        width,
        height};
}

} // namespace

std::vector<OverviewCard> computeOverviewLayout(
    const Rect& display,
    const std::vector<Rect>& sourceBounds,
    OverviewLayoutConfig config) {

    std::vector<OverviewCard> cards;
    if (sourceBounds.empty() || display.width <= 0.0 || display.height <= 0.0) {
        return cards;
    }

    const auto margin = std::clamp(config.margin, 0.0, std::min(display.width, display.height) * 0.2);
    const auto titleHeight = std::max(0.0, config.titleHeight);
    const auto gap = std::max(0.0, config.gap);
    const auto labelHeight = std::max(0.0, config.labelHeight);
    const auto availableWidth = std::max(1.0, display.width - margin * 2.0);
    const auto availableHeight = std::max(
        1.0,
        display.height - margin * 2.0 - titleHeight);

    const auto count = sourceBounds.size();
    auto maximumColumns = std::max(1.0, config.maximumColumns);
    const auto widthLimitedColumns = std::max(
        1.0,
        std::floor((availableWidth + gap) / (config.minimumCardWidth + gap)));
    maximumColumns = std::min(maximumColumns, widthLimitedColumns);

    auto columns = std::clamp(
        static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(count)))),
        std::size_t{1},
        static_cast<std::size_t>(maximumColumns));
    if (count == 1) {
        columns = 1;
    } else if (count == 2) {
        columns = std::min<std::size_t>(2, static_cast<std::size_t>(maximumColumns));
    }
    const auto rows = (count + columns - 1) / columns;

    const auto cellWidth =
        std::max(1.0, (availableWidth - gap * static_cast<double>(columns - 1)) /
            static_cast<double>(columns));
    const auto cellHeight =
        std::max(1.0, (availableHeight - gap * static_cast<double>(rows - 1)) /
            static_cast<double>(rows));
    const auto usedWidth =
        cellWidth * static_cast<double>(columns) + gap * static_cast<double>(columns - 1);
    const auto usedHeight =
        cellHeight * static_cast<double>(rows) + gap * static_cast<double>(rows - 1);
    const auto originX = display.x + (display.width - usedWidth) * 0.5;
    const auto originY = display.y + margin + titleHeight +
        (availableHeight - usedHeight) * 0.5;

    cards.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto column = index % columns;
        const auto row = index / columns;
        const auto cell = Rect{
            originX + static_cast<double>(column) * (cellWidth + gap),
            originY + static_cast<double>(row) * (cellHeight + gap),
            cellWidth,
            cellHeight};

        auto source = sourceBounds[index];
        source.width = std::max(1.0, source.width);
        source.height = std::max(1.0, source.height);
        const auto thumbnail = centeredFit(source, cell, labelHeight);
        cards.push_back(OverviewCard{cell, thumbnail});
    }
    return cards;
}

} // namespace gesture
