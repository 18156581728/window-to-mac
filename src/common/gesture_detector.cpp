#include "gesture/gesture_detector.hpp"

#include <algorithm>
#include <cmath>

namespace gesture {
namespace {

constexpr double kNanosecondsPerSecond = 1'000'000'000.0;
constexpr double kNanosecondsPerMillisecond = 1'000'000.0;

double millisecondsBetween(std::int64_t later, std::int64_t earlier) noexcept {
    return static_cast<double>(later - earlier) / kNanosecondsPerMillisecond;
}

} // namespace

GestureDetector::GestureDetector(GestureConfig config) : config_(config) {}

void GestureDetector::setNavigationContext(NavigationContext context) noexcept {
    navigation_ = context;
}

const GestureConfig& GestureDetector::config() const noexcept {
    return config_;
}

void GestureDetector::beginCandidate(const ContactFrame& frame, std::uint8_t activeContacts) noexcept {
    sessionActive_ = true;
    sessionId_ = nextSessionId_++;
    phase_ = GesturePhase::Candidate;
    axis_ = GestureAxis::None;
    cancelReason_ = CancelReason::None;
    candidateStartNs_ = frame.timestampNs;
    lastFrameNs_ = frame.timestampNs;
    stableFrames_ = 1;
    lastActiveContacts_ = activeContacts;
    motionSamples_.clear();
    trackedContactCount_ = 0;
    trackedContactIds_.fill(0);
    trackedContactPositions_.fill(Point{});

    for (const auto& contact : frame.contacts) {
        if (trackedContactCount_ >= trackedContactIds_.size()) {
            break;
        }
        if (!contact.tip || !contact.confidence) {
            continue;
        }
        trackedContactIds_[trackedContactCount_] = contact.id;
        trackedContactPositions_[trackedContactCount_] = Point{contact.x, contact.y};
        ++trackedContactCount_;
    }

    if (const auto centroid = trackedMotionPoint(frame)) {
        origin_ = *centroid;
        lastCentroid_ = *centroid;
        filteredCentroid_ = *centroid;
        appendMotionSample(frame, *centroid);
    }
}

std::optional<Point> GestureDetector::trackedMotionPoint(const ContactFrame& frame) noexcept {
    if (trackedContactCount_ == 0) {
        return std::nullopt;
    }

    for (std::size_t trackedIndex = 0; trackedIndex < trackedContactCount_; ++trackedIndex) {
        const auto trackedId = trackedContactIds_[trackedIndex];
        for (std::size_t contactIndex = 0;
             contactIndex < std::min<std::size_t>(frame.contactCount, frame.contacts.size());
             ++contactIndex) {
            const auto& contact = frame.contacts[contactIndex];
            if (contact.tip && contact.confidence && contact.id == trackedId) {
                trackedContactPositions_[trackedIndex] = Point{contact.x, contact.y};
                break;
            }
        }
    }

    Point centroid{};
    for (std::size_t i = 0; i < trackedContactCount_; ++i) {
        centroid.x += trackedContactPositions_[i].x;
        centroid.y += trackedContactPositions_[i].y;
    }
    centroid.x /= static_cast<double>(trackedContactCount_);
    centroid.y /= static_cast<double>(trackedContactCount_);
    return centroid;
}

void GestureDetector::appendMotionSample(const ContactFrame& frame, Point centroid) {
    motionSamples_.push_back(MotionSample{frame.timestampNs, centroid});

    const auto cutoff = frame.timestampNs -
        static_cast<std::int64_t>(config_.velocityWindowMs * kNanosecondsPerMillisecond);
    while (motionSamples_.size() > 2 && motionSamples_.front().timestampNs < cutoff) {
        motionSamples_.pop_front();
    }
}

double GestureDetector::horizontalVelocityMmPerSecond() const noexcept {
    if (motionSamples_.size() < 2) {
        return 0.0;
    }
    const auto& first = motionSamples_.front();
    const auto& last = motionSamples_.back();
    const auto elapsedSeconds =
        static_cast<double>(last.timestampNs - first.timestampNs) / kNanosecondsPerSecond;
    if (elapsedSeconds <= 0.0) {
        return 0.0;
    }
    return (last.centroid.x - first.centroid.x) * lastPanelWidthMm_ / elapsedSeconds;
}

double GestureDetector::verticalVelocityMmPerSecond() const noexcept {
    if (motionSamples_.size() < 2) {
        return 0.0;
    }
    const auto& first = motionSamples_.front();
    const auto& last = motionSamples_.back();
    const auto elapsedSeconds =
        static_cast<double>(last.timestampNs - first.timestampNs) / kNanosecondsPerSecond;
    if (elapsedSeconds <= 0.0) {
        return 0.0;
    }
    // Screen Y grows downward; negative velocity means an upward gesture.
    return (last.centroid.y - first.centroid.y) * lastPanelHeightMm_ / elapsedSeconds;
}

GestureUpdate GestureDetector::makeUpdate(std::uint8_t activeContacts) const noexcept {
    GestureUpdate update{};
    update.phase = phase_;
    update.axis = axis_;
    update.cancelReason = cancelReason_;
    update.sessionId = sessionId_;
    update.activeContacts = activeContacts;
    update.displacementXMm = displacementMm_.x;
    update.displacementYMm = displacementMm_.y;
    update.pageProgress = displacementMm_.x / config_.pageTravelMm;
    update.overviewProgress = -displacementMm_.y / config_.overviewTravelMm;
    update.atPageBoundary =
        navigation_.pageCount > 0 &&
        ((update.displacementXMm > 0.0 && navigation_.currentIndex == 0) ||
         (update.displacementXMm < 0.0 &&
          navigation_.currentIndex + 1 >= navigation_.pageCount));
    return update;
}

GestureUpdate GestureDetector::finish(const ContactFrame& frame, std::uint8_t activeContacts) {
    auto update = makeUpdate(activeContacts);

    if (axis_ == GestureAxis::None) {
        cancelReason_ = CancelReason::NoDirection;
        phase_ = GesturePhase::Cancelled;
        clearSession();
        update.phase = phase_;
        update.cancelReason = cancelReason_;
        return update;
    }

    const auto horizontalVelocity = horizontalVelocityMmPerSecond();
    const auto verticalVelocity = verticalVelocityMmPerSecond();

    if (axis_ == GestureAxis::Horizontal) {
        const auto directionIsBlocked =
            (displacementMm_.x > 0.0 && navigation_.currentIndex == 0) ||
            (displacementMm_.x < 0.0 &&
             navigation_.currentIndex + 1 >= navigation_.pageCount);
        const auto positionCommits = std::abs(update.pageProgress) >= config_.pageCommitRatio;
        const auto velocityCommits = std::abs(horizontalVelocity) >= config_.flingMmPerSecond;

        if (directionIsBlocked) {
            cancelReason_ = CancelReason::PageBoundary;
            phase_ = GesturePhase::Cancelled;
        } else if (!positionCommits && !velocityCommits) {
            cancelReason_ = CancelReason::NoMovement;
            phase_ = GesturePhase::Cancelled;
        } else {
            if ((positionCommits ? displacementMm_.x : horizontalVelocity) < 0.0) {
                update.command = GestureCommand::NextPage;
            } else {
                update.command = GestureCommand::PreviousPage;
            }
            phase_ = GesturePhase::Completed;
        }
    } else {
        const auto positionCommits =
            std::abs(update.overviewProgress) >= config_.overviewCommitRatio;
        const auto velocityCommits = std::abs(verticalVelocity) >= config_.flingMmPerSecond;
        if (!positionCommits && !velocityCommits) {
            cancelReason_ = CancelReason::NoMovement;
            phase_ = GesturePhase::Cancelled;
        } else {
            const auto upwardMovement =
                (positionCommits ? update.overviewProgress : -verticalVelocity) > 0.0;
            update.command =
                upwardMovement ? GestureCommand::ShowOverview : GestureCommand::ShowAppExpose;
            phase_ = GesturePhase::Completed;
        }
    }

    update.phase = phase_;
    update.cancelReason = cancelReason_;
    lastFrameNs_ = frame.timestampNs;
    clearSession();
    return update;
}

GestureUpdate GestureDetector::process(const ContactFrame& frame) {
    const auto activeContacts = activeContactCount(frame);
    const auto actualFrameGapMs =
        lastFrameNs_ != 0 ? millisecondsBetween(frame.timestampNs, lastFrameNs_) : 0.0;

    if (!sessionActive_) {
        if (activeContacts >= 4) {
            beginCandidate(frame, activeContacts);
        }
        return makeUpdate(activeContacts);
    }

    if (actualFrameGapMs > config_.maximumFrameGapMs) {
        cancelReason_ = CancelReason::InputTimeout;
        phase_ = GesturePhase::Cancelled;
        auto update = makeUpdate(activeContacts);
        clearSession();
        return update;
    }

    if (activeContacts == 0) {
        return finish(frame, activeContacts);
    }

    lastFrameNs_ = frame.timestampNs;
    lastActiveContacts_ = activeContacts;
    lastPanelWidthMm_ = frame.panelWidthMm;
    lastPanelHeightMm_ = frame.panelHeightMm;

    const auto centroid = trackedMotionPoint(frame);
    if (!centroid) {
        cancelReason_ = CancelReason::NoDirection;
        phase_ = GesturePhase::Cancelled;
        auto update = makeUpdate(activeContacts);
        clearSession();
        return update;
    }

    const auto candidateAgeMs = millisecondsBetween(frame.timestampNs, candidateStartNs_);
    if (phase_ == GesturePhase::Candidate &&
        stableFrames_ < config_.stableFrameCount &&
        candidateAgeMs > config_.candidateWindowMs) {
        cancelReason_ = CancelReason::CandidateTimeout;
        phase_ = GesturePhase::Cancelled;
        auto update = makeUpdate(activeContacts);
        clearSession();
        return update;
    }

    if (activeContacts >= 4) {
        ++stableFrames_;
    }

    if (stableFrames_ < config_.stableFrameCount) {
        return makeUpdate(activeContacts);
    }

    const auto filterWeight =
        std::clamp(config_.positionFilterWeight, 0.05, 1.0);
    filteredCentroid_.x += (centroid->x - filteredCentroid_.x) * filterWeight;
    filteredCentroid_.y += (centroid->y - filteredCentroid_.y) * filterWeight;
    lastCentroid_ = filteredCentroid_;
    appendMotionSample(frame, *centroid);
    displacementMm_.x = (lastCentroid_.x - origin_.x) * frame.panelWidthMm;
    displacementMm_.y = (lastCentroid_.y - origin_.y) * frame.panelHeightMm;

    if (axis_ == GestureAxis::None) {
        const auto absX = std::abs(displacementMm_.x);
        const auto absY = std::abs(displacementMm_.y);
        const auto dominant = std::max(absX, absY);
        const auto minor = std::min(absX, absY);
        if (dominant >= config_.axisLockMm &&
            dominant >= minor * config_.axisDominanceRatio) {
            axis_ = absX >= absY ? GestureAxis::Horizontal : GestureAxis::Vertical;
            phase_ = GesturePhase::Tracking;
        }
    }

    return makeUpdate(activeContacts);
}

void GestureDetector::clearSession() noexcept {
    sessionActive_ = false;
    stableFrames_ = 0;
    motionSamples_.clear();
    trackedContactCount_ = 0;
    trackedContactIds_.fill(0);
    trackedContactPositions_.fill(Point{});
}

void GestureDetector::reset() noexcept {
    phase_ = GesturePhase::Idle;
    axis_ = GestureAxis::None;
    cancelReason_ = CancelReason::None;
    sessionId_ = 0;
    candidateStartNs_ = 0;
    lastFrameNs_ = 0;
    origin_ = {};
    lastCentroid_ = {};
    filteredCentroid_ = {};
    displacementMm_ = {};
    stableFrames_ = 0;
    lastActiveContacts_ = 0;
    clearSession();
}

} // namespace gesture

