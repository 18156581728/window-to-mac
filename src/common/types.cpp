#include "gesture/types.hpp"

#include <algorithm>

namespace gesture {

std::uint8_t activeContactCount(const ContactFrame& frame) noexcept {
    std::uint8_t count = 0;
    const auto boundedCount = std::min<std::size_t>(frame.contactCount, frame.contacts.size());
    for (std::size_t i = 0; i < boundedCount; ++i) {
        const auto& contact = frame.contacts[i];
        if (contact.tip && contact.confidence) {
            ++count;
        }
    }
    return count;
}

std::optional<Point> activeCentroid(const ContactFrame& frame) noexcept {
    Point centroid{};
    std::uint8_t count = 0;
    const auto boundedCount = std::min<std::size_t>(frame.contactCount, frame.contacts.size());
    for (std::size_t i = 0; i < boundedCount; ++i) {
        const auto& contact = frame.contacts[i];
        if (!contact.tip || !contact.confidence) {
            continue;
        }
        centroid.x += contact.x;
        centroid.y += contact.y;
        ++count;
    }

    if (count == 0) {
        return std::nullopt;
    }

    centroid.x /= count;
    centroid.y /= count;
    return centroid;
}

} // namespace gesture

