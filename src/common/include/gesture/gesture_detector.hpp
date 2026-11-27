#pragma once

#include "gesture/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace gesture {

struct GestureConfig {
    double candidateWindowMs{40.0};
    double maximumFrameGapMs{120.0};
    std::uint32_t stableFrameCount{2};
    double deadZoneMm{1.0};
    double axisLockMm{2.0};
    double axisDominanceRatio{1.15};
    double pageTravelMm{60.0};
    double pageCommitRatio{0.18};
    double overviewTravelMm{60.0};
    double overviewCommitRatio{0.05};
    double flingMmPerSecond{180.0};
    double velocityWindowMs{50.0};
    double positionFilterWeight{0.55};
};

struct NavigationContext {
    std::size_t pageCount{};
    std::size_t currentIndex{};
};

struct GestureUpdate {
    GesturePhase phase{GesturePhase::Idle};
    GestureAxis axis{GestureAxis::None};
    CancelReason cancelReason{CancelReason::None};
    std::uint64_t sessionId{};
    std::uint8_t activeContacts{};
    double displacementXMm{};
    double displacementYMm{};
    double pageProgress{};
    double overviewProgress{};
    bool atPageBoundary{};
    std::optional<GestureCommand> command{};
};

class GestureDetector {
public:
    GestureDetector() = default;
    explicit GestureDetector(GestureConfig config);

    void setNavigationContext(NavigationContext context) noexcept;
    [[nodiscard]] const GestureConfig& config() const noexcept;

    [[nodiscard]] GestureUpdate process(const ContactFrame& frame);
    void reset() noexcept;

private:
    struct MotionSample {
        std::int64_t timestampNs{};
        Point centroid{};
    };

    void beginCandidate(const ContactFrame& frame, std::uint8_t activeContacts) noexcept;
    void appendMotionSample(const ContactFrame& frame, Point centroid);
    [[nodiscard]] std::optional<Point> trackedMotionPoint(const ContactFrame& frame) noexcept;
    [[nodiscard]] double verticalVelocityMmPerSecond() const noexcept;
    [[nodiscard]] double horizontalVelocityMmPerSecond() const noexcept;
    [[nodiscard]] GestureUpdate finish(const ContactFrame& frame, std::uint8_t activeContacts);
    [[nodiscard]] GestureUpdate makeUpdate(std::uint8_t activeContacts) const noexcept;
    void clearSession() noexcept;

    GestureConfig config_{};
    NavigationContext navigation_{};
    GesturePhase phase_{GesturePhase::Idle};
    GestureAxis axis_{GestureAxis::None};
    CancelReason cancelReason_{CancelReason::None};
    std::uint64_t nextSessionId_{1};
    std::uint64_t sessionId_{};
    std::int64_t candidateStartNs_{};
    std::int64_t lastFrameNs_{};
    Point origin_{};
    Point lastCentroid_{};
    Point filteredCentroid_{};
    Point displacementMm_{};
    double lastPanelWidthMm_{100.0};
    double lastPanelHeightMm_{70.0};
    std::array<std::uint16_t, kMaxContacts> trackedContactIds_{};
    std::array<Point, kMaxContacts> trackedContactPositions_{};
    std::size_t trackedContactCount_{};
    std::uint32_t stableFrames_{};
    std::uint8_t lastActiveContacts_{};
    bool sessionActive_{};
    std::deque<MotionSample> motionSamples_{};
};

} // namespace gesture

