#include "gesture/gesture_detector.hpp"
#include "gesture/driver_protocol.hpp"
#include "gesture/overview_layout.hpp"
#include "gesture/page_slide.hpp"
#include "gesture/ptp/hid_descriptor.hpp"
#include "gesture/ptp/report_decoder.hpp"
#include "gesture/ptp/synaptics_report.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

class TestFailure final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            throw TestFailure(std::string("check failed: ") + #condition + \
                " at " + __FILE__ + ":" + std::to_string(__LINE__)); \
        } \
    } while (false)

void checkNear(double actual, double expected, double epsilon = 1e-9) {
    if (std::abs(actual - expected) > epsilon) {
        throw TestFailure(
            "expected " + std::to_string(expected) + ", got " + std::to_string(actual));
    }
}

class BitWriter {
public:
    void write(std::uint32_t value, std::uint32_t bitCount) {
        for (std::uint32_t bit = 0; bit < bitCount; ++bit) {
            if (bitIndex_ / 8 >= bytes_.size()) {
                bytes_.push_back(0);
            }
            if ((value & (1U << bit)) != 0) {
                bytes_[bitIndex_ / 8] |= static_cast<std::uint8_t>(1U << (bitIndex_ % 8));
            }
            ++bitIndex_;
        }
    }

    [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept {
        return bytes_;
    }

private:
    std::vector<std::uint8_t> bytes_;
    std::size_t bitIndex_{};
};

std::vector<std::uint8_t> buildFourContactDescriptor() {
    return {
        0x05, 0x0D,                   // Usage Page (Digitizers)
        0x09, 0x05,                   // Usage (Touch Pad)
        0xA1, 0x01,                   // Collection (Application)
        0x85, 0x01,                   // Report ID (1)

        0x75, 0x10,                   // Report Size (16)
        0x95, 0x01,                   // Report Count (1)
        0x27, 0xFF, 0xFF, 0x00, 0x00, // Logical Maximum (65535)
        0x09, 0x56,                   // Usage (Scan Time)
        0x81, 0x02,                   // Input (Data,Var,Abs)

        0x75, 0x08,                   // Report Size (8)
        0x95, 0x01,                   // Report Count (1)
        0x25, 0x0F,                   // Logical Maximum (15)
        0x09, 0x54,                   // Usage (Contact Count)
        0x81, 0x02,                   // Input

        0x75, 0x01,                   // Report Size (1)
        0x95, 0x04,                   // Report Count (4)
        0x25, 0x01,                   // Logical Maximum (1)
        0x09, 0x42,                   // Usage (Tip Switch)
        0x81, 0x02,                   // Input
        0x09, 0x47,                   // Usage (Confidence)
        0x81, 0x02,                   // Input

        0x75, 0x08,                   // Report Size (8)
        0x95, 0x04,                   // Report Count (4)
        0x25, 0x0F,                   // Logical Maximum (15)
        0x09, 0x51,                   // Usage (Contact Identifier)
        0x81, 0x02,                   // Input

        0x05, 0x01,                   // Usage Page (Generic Desktop)
        0x75, 0x10,                   // Report Size (16)
        0x95, 0x04,                   // Report Count (4)
        0x26, 0xFF, 0x0F,             // Logical Maximum (4095)
        0x09, 0x30,                   // Usage (X)
        0x81, 0x02,                   // Input
        0x09, 0x31,                   // Usage (Y)
        0x81, 0x02,                   // Input

        0xC0                          // End Collection
    };
}

std::vector<std::uint8_t> buildFourContactReport() {
    BitWriter writer;
    writer.write(0x01, 8);   // Report ID
    writer.write(500, 16);   // Scan time
    writer.write(4, 8);      // Contact count
    writer.write(0x0F, 4);   // Four tip switches.
    writer.write(0x0F, 4);   // Four confidence bits.
    writer.write(1, 8);
    writer.write(2, 8);
    writer.write(3, 8);
    writer.write(4, 8);
    writer.write(0, 16);
    writer.write(1000, 16);
    writer.write(2000, 16);
    writer.write(3000, 16);
    writer.write(0, 16);
    writer.write(500, 16);
    writer.write(1000, 16);
    writer.write(1500, 16);
    return writer.bytes();
}

gesture::ContactFrame makeFrame(
    std::int64_t timestampNs,
    double dxMm,
    double dyMm,
    std::uint8_t contactCount = 4) {

    gesture::ContactFrame frame{};
    frame.timestampNs = timestampNs;
    frame.sequence = static_cast<std::uint32_t>(timestampNs / 1'000'000);
    frame.panelWidthMm = 100.0;
    frame.panelHeightMm = 70.0;
    frame.reportedContactCount = contactCount;
    frame.contactCount = contactCount;

    constexpr double baseX[] = {0.20, 0.40, 0.60, 0.80, 0.50};
    constexpr double baseY[] = {0.50, 0.50, 0.50, 0.50, 0.45};
    for (std::uint8_t i = 0; i < contactCount; ++i) {
        frame.contacts[i] = gesture::Contact{
            static_cast<std::uint16_t>(i + 1),
            baseX[i] + dxMm / frame.panelWidthMm,
            baseY[i] + dyMm / frame.panelHeightMm,
            true,
            true};
    }
    return frame;
}

gesture::GestureDetector makeDetector() {
    gesture::GestureConfig config{};
    config.candidateWindowMs = 40.0;
    config.stableFrameCount = 2;
    config.axisLockMm = 2.0;
    config.pageTravelMm = 60.0;
    config.pageCommitRatio = 0.18;
    config.overviewCommitRatio = 0.05;
    config.flingMmPerSecond = 180.0;
    config.positionFilterWeight = 1.0;
    gesture::GestureDetector detector(config);
    detector.setNavigationContext(gesture::NavigationContext{3, 1});
    return detector;
}

void testDescriptorAndReportDecode() {
    const auto descriptorBytes = buildFourContactDescriptor();
    const auto parsed = gesture::ptp::DescriptorParser::parse(descriptorBytes);
    CHECK(parsed);
    CHECK(parsed.descriptor->precisionTouchpad);
    CHECK(parsed.descriptor->hasReportIds);
    CHECK(parsed.descriptor->maxContacts >= 4);

    gesture::ptp::ReportDecoder decoder(*parsed.descriptor);
    const auto report = buildFourContactReport();
    const auto decoded = decoder.decode(report, 1'000'000, 7);
    CHECK(decoded);
    CHECK(decoded.frame->contactCount == 4);
    CHECK(gesture::activeContactCount(*decoded.frame) == 4);
    CHECK(decoded.frame->contacts[0].id == 1);
    CHECK(decoded.frame->contacts[3].id == 4);
    checkNear(decoded.frame->contacts[0].x, 0.0);
    checkNear(decoded.frame->contacts[2].x, 2000.0 / 4095.0);
    checkNear(decoded.frame->contacts[1].y, 500.0 / 4095.0, 1e-12);
}

void testDriverProtocolLayout() {
    using gesture::driver_protocol::FramePacket;
    CHECK(gesture::driver_protocol::kProtocolVersion == 1);
    CHECK(sizeof(gesture::driver_protocol::ContactSample) == 12);
    CHECK(sizeof(FramePacket) == 100);
    CHECK(sizeof(gesture::driver_protocol::DriverDiagnostics) == 64);
    FramePacket packet{};
    CHECK(packet.magic == gesture::driver_protocol::kProtocolMagic);
    CHECK(packet.structureSize == sizeof(FramePacket));
}

void testTargetSynapticsReportDecodeAndSuppression() {
    std::array<std::uint8_t, 30> report{};
    report[0] = 3;
    for (std::uint8_t index = 0; index < 4; ++index) {
        const auto offset = 1 + index * 5;
        report[offset] = static_cast<std::uint8_t>(0x03U | ((index + 1) << 2U));
        const auto x = static_cast<std::uint16_t>(100 + index * 200);
        const auto y = static_cast<std::uint16_t>(50 + index * 100);
        report[offset + 1] = static_cast<std::uint8_t>(x & 0xFF);
        report[offset + 2] = static_cast<std::uint8_t>(x >> 8);
        report[offset + 3] = static_cast<std::uint8_t>(y & 0xFF);
        report[offset + 4] = static_cast<std::uint8_t>(y >> 8);
    }
    report[26] = 0x34;
    report[27] = 0x12;
    report[28] = 4;
    report[29] = 1;

    gesture::ptp::SynapticsFrame frame{};
    CHECK(gesture::ptp::decodeSynapticsPtpReport(
        report.data(),
        report.size(),
        frame));
    CHECK(frame.reportedContactCount == 4);
    CHECK(frame.activeContactCount == 4);
    CHECK(frame.scanTime == 0x1234);
    CHECK(frame.contacts[0].id == 1);
    CHECK(frame.contacts[3].id == 4);
    CHECK(frame.contacts[2].rawX == 500);
    CHECK(frame.contacts[1].rawY == 150);

    gesture::ptp::suppressSynapticsPtpContacts(report.data(), report.size());
    CHECK(report[28] == 0);
    for (std::uint8_t index = 0; index < 5; ++index) {
        CHECK((report[1 + index * 5] & 0x01U) == 0);
    }
    CHECK((report[1] & 0x02U) != 0);
}

void testRightSwipeSelectsPreviousPage() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    (void)detector.process(makeFrame(16'000'000, 12.0, 0.0));
    const auto result = detector.process(makeFrame(24'000'000, 12.0, 0.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Completed);
    CHECK(result.axis == gesture::GestureAxis::Horizontal);
    CHECK(result.command == gesture::GestureCommand::PreviousPage);
    checkNear(result.pageProgress, 0.20);
}

void testLeftSwipeSelectsNextPage() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    (void)detector.process(makeFrame(16'000'000, -12.0, 0.0));
    const auto result = detector.process(makeFrame(24'000'000, -12.0, 0.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Completed);
    CHECK(result.command == gesture::GestureCommand::NextPage);
}

void testUpSwipeOpensOverview() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    (void)detector.process(makeFrame(16'000'000, 0.0, -6.0));
    const auto result = detector.process(makeFrame(24'000'000, 0.0, -6.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Completed);
    CHECK(result.axis == gesture::GestureAxis::Vertical);
    CHECK(result.command == gesture::GestureCommand::ShowOverview);
}

void testDownSwipeOpensAppExpose() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    (void)detector.process(makeFrame(16'000'000, 0.0, 6.0));
    const auto result = detector.process(makeFrame(24'000'000, 0.0, 6.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Completed);
    CHECK(result.command == gesture::GestureCommand::ShowAppExpose);
}

void testReverseCancelsPageCommit() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    (void)detector.process(makeFrame(16'000'000, 12.0, 0.0));
    (void)detector.process(makeFrame(24'000'000, 0.0, 0.0));
    const auto result = detector.process(makeFrame(32'000'000, 0.0, 0.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Cancelled);
    CHECK(!result.command.has_value());
}

void testPageBoundaryDoesNotCommit() {
    auto detector = makeDetector();
    detector.setNavigationContext(gesture::NavigationContext{3, 0});
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    (void)detector.process(makeFrame(16'000'000, 12.0, 0.0));
    const auto result = detector.process(makeFrame(24'000'000, 12.0, 0.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Cancelled);
    CHECK(result.cancelReason == gesture::CancelReason::PageBoundary);
    CHECK(!result.command.has_value());
}

void testSingleFourFingerFrameCancels() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    const auto result = detector.process(makeFrame(8'000'000, 0.0, 0.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Cancelled);
    CHECK(result.cancelReason == gesture::CancelReason::NoDirection);
}

void testCandidateTimeoutCancels() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    const auto result = detector.process(makeFrame(50'000'000, 0.0, 0.0));
    CHECK(result.phase == gesture::GesturePhase::Cancelled);
    CHECK(result.cancelReason == gesture::CancelReason::CandidateTimeout);
}

void testReducingToThreeFingersKeepsSession() {
    auto detector = makeDetector();
    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    const auto tracking = detector.process(makeFrame(16'000'000, 12.0, 0.0, 3));
    CHECK(tracking.phase == gesture::GesturePhase::Tracking);
    const auto result = detector.process(makeFrame(24'000'000, 12.0, 0.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Completed);
    CHECK(result.command == gesture::GestureCommand::PreviousPage);
}

void testFlingCommitsBeforePositionThreshold() {
    gesture::GestureConfig config{};
    config.axisLockMm = 2.0;
    config.pageTravelMm = 60.0;
    config.pageCommitRatio = 0.18;
    config.flingMmPerSecond = 180.0;
    gesture::GestureDetector detector(config);
    detector.setNavigationContext(gesture::NavigationContext{3, 1});

    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    (void)detector.process(makeFrame(16'000'000, -4.0, 0.0));
    const auto result = detector.process(makeFrame(24'000'000, -4.0, 0.0, 0));
    CHECK(result.phase == gesture::GesturePhase::Completed);
    CHECK(result.command == gesture::GestureCommand::NextPage);
}

void testPositionFilterDampsAlternatingJitter() {
    gesture::GestureConfig config{};
    config.axisLockMm = 2.0;
    config.pageTravelMm = 60.0;
    config.pageCommitRatio = 0.18;
    config.flingMmPerSecond = 10'000.0;
    config.positionFilterWeight = 0.35;
    gesture::GestureDetector detector(config);
    detector.setNavigationContext(gesture::NavigationContext{3, 1});

    (void)detector.process(makeFrame(0, 0.0, 0.0));
    (void)detector.process(makeFrame(8'000'000, 0.0, 0.0));
    const auto first = detector.process(makeFrame(16'000'000, 12.0, 0.0));
    for (int index = 0; index < 5; ++index) {
        (void)detector.process(makeFrame(
            24'000'000 + index * 8'000'000,
            20.0,
            0.0));
    }
    const auto beforeJitter =
        detector.process(makeFrame(64'000'000, 20.0, 0.0));
    const auto jitterDown =
        detector.process(makeFrame(72'000'000, 15.0, 0.0));
    const auto jitterUp =
        detector.process(makeFrame(80'000'000, 25.0, 0.0));

    CHECK(first.phase == gesture::GesturePhase::Tracking);
    CHECK(jitterDown.pageProgress < beforeJitter.pageProgress);
    CHECK(jitterUp.pageProgress > jitterDown.pageProgress);
    CHECK(std::abs(jitterUp.pageProgress - jitterDown.pageProgress) < 0.06);
    CHECK(std::abs(first.pageProgress) < 0.20);
}

void testPageSlideIsOneToOneWithZeroGap() {
    const gesture::Rect display{0.0, 0.0, 1920.0, 1080.0};
    const auto layout = gesture::computePageSlide(display, 0.25, true, true);
    checkNear(layout.current.x, 480.0);
    checkNear(layout.current.width, 1920.0);
    checkNear(layout.previous.x, -1440.0);
    checkNear(layout.next.x, 2400.0);
    checkNear(layout.current.x - layout.previous.x, display.width);
    checkNear(layout.next.x - layout.current.x, display.width);
    CHECK(!layout.rubberBanding);
}

void testPageSlideBoundaryRubberBand() {
    const gesture::Rect display{0.0, 0.0, 1000.0, 700.0};
    const auto layout = gesture::computePageSlide(display, 0.50, false, true);
    CHECK(layout.rubberBanding);
    checkNear(layout.effectiveProgress, 0.15);
    checkNear(layout.current.x, 150.0);
    checkNear(layout.current.width, 1000.0);

    const auto trailing = gesture::computePageSlide(
        display,
        -0.50,
        true,
        false);
    CHECK(trailing.rubberBanding);
    checkNear(trailing.effectiveProgress, -0.15);
    checkNear(trailing.current.x, -150.0);
    checkNear(trailing.current.width, 1000.0);
}

void testPageSlideSettleUsesTakeoverPositionAndDirection() {
    checkNear(gesture::pageSlideVisiblePage(0, -0.60), 0.60);
    CHECK(
        gesture::pageSlideSettlePage(
            0.40,
            gesture::PageSlideSettleDirection::Previous,
            3) == 0);
    CHECK(
        gesture::pageSlideSettlePage(
            0.40,
            gesture::PageSlideSettleDirection::Next,
            3) == 1);
    CHECK(
        gesture::pageSlideSettlePage(
            0.80,
            gesture::PageSlideSettleDirection::Next,
            3) == 1);
    CHECK(
        gesture::pageSlideSettlePage(
            1.00,
            gesture::PageSlideSettleDirection::Next,
            3) == 2);
    CHECK(
        gesture::pageSlideSettlePage(
            1.00,
            gesture::PageSlideSettleDirection::Previous,
            3) == 0);
    CHECK(
        gesture::pageSlideSettlePage(
            -0.50,
            gesture::PageSlideSettleDirection::Nearest,
            3) == 0);
    CHECK(
        gesture::pageSlideSettlePage(
            -0.50,
            gesture::PageSlideSettleDirection::Previous,
            3) == 0);
    CHECK(
        gesture::pageSlideSettlePage(
            2.50,
            gesture::PageSlideSettleDirection::Nearest,
            3) == 2);
    CHECK(
        gesture::pageSlideSettlePage(
            2.50,
            gesture::PageSlideSettleDirection::Next,
            3) == 2);
}

void testPageSlideThumbnailPreservesSourceAspect() {
    const gesture::Rect source{0.0, 0.0, 1920.0, 1200.0};
    const gesture::Rect page{0.0, 0.0, 1920.0, 1152.0};
    const auto fitted = gesture::fitRectInside(source, page);
    checkNear(fitted.height, 1152.0);
    checkNear(fitted.width, 1843.2);
    checkNear(fitted.x, 38.4);
    checkNear(fitted.width / fitted.height, source.width / source.height);
}

void testOverviewLayoutFitsWindowsIntoNonOverlappingCards() {
    const gesture::Rect display{0.0, 0.0, 1920.0, 1080.0};
    const std::vector<gesture::Rect> windows{
        {0.0, 0.0, 1920.0, 1040.0},
        {120.0, 80.0, 1280.0, 720.0},
        {-900.0, 100.0, 1000.0, 700.0},
        {300.0, 300.0, 800.0, 600.0},
    };
    const auto cards = gesture::computeOverviewLayout(display, windows);
    CHECK(cards.size() == windows.size());
    for (std::size_t index = 0; index < cards.size(); ++index) {
        const auto& card = cards[index];
        CHECK(card.frame.x >= 0.0);
        CHECK(card.frame.y >= 0.0);
        CHECK(card.frame.x + card.frame.width <= display.width);
        CHECK(card.frame.y + card.frame.height <= display.height);
        CHECK(card.thumbnail.width <= card.frame.width);
        CHECK(card.thumbnail.height <= card.frame.height);
        const auto sourceAspect = windows[index].width / windows[index].height;
        const auto thumbnailAspect = card.thumbnail.width / card.thumbnail.height;
        checkNear(sourceAspect, thumbnailAspect, 1e-6);
        for (std::size_t other = index + 1; other < cards.size(); ++other) {
            const auto& candidate = cards[other];
            const auto overlaps =
                card.frame.x < candidate.frame.x + candidate.frame.width &&
                candidate.frame.x < card.frame.x + card.frame.width &&
                card.frame.y < candidate.frame.y + candidate.frame.height &&
                candidate.frame.y < card.frame.y + card.frame.height;
            CHECK(!overlaps);
        }
    }
}

struct TestCase {
    const char* name;
    std::function<void()> body;
};

} // namespace

int main() {
    const std::vector<TestCase> tests{
        {"descriptor and report decode", testDescriptorAndReportDecode},
        {"driver protocol layout", testDriverProtocolLayout},
        {"target Synaptics report decode and suppression", testTargetSynapticsReportDecodeAndSuppression},
        {"right swipe selects previous page", testRightSwipeSelectsPreviousPage},
        {"left swipe selects next page", testLeftSwipeSelectsNextPage},
        {"up swipe opens overview", testUpSwipeOpensOverview},
        {"down swipe opens app expose", testDownSwipeOpensAppExpose},
        {"reverse cancels page commit", testReverseCancelsPageCommit},
        {"page boundary does not commit", testPageBoundaryDoesNotCommit},
        {"single four-finger frame cancels", testSingleFourFingerFrameCancels},
        {"candidate timeout cancels", testCandidateTimeoutCancels},
        {"reducing to three fingers keeps session", testReducingToThreeFingersKeepsSession},
        {"fling commits before position threshold", testFlingCommitsBeforePositionThreshold},
        {"position filter damps alternating jitter", testPositionFilterDampsAlternatingJitter},
        {"page slide is one-to-one with zero gap", testPageSlideIsOneToOneWithZeroGap},
        {"page slide boundary rubber band", testPageSlideBoundaryRubberBand},
        {"page slide settle uses takeover position and direction", testPageSlideSettleUsesTakeoverPositionAndDirection},
        {"page slide thumbnail preserves source aspect", testPageSlideThumbnailPreservesSourceAspect},
        {"overview layout fits windows without overlap", testOverviewLayoutFitsWindowsIntoNonOverlappingCards},
    };

    std::size_t passed = 0;
    for (const auto& test : tests) {
        try {
            test.body();
            ++passed;
            std::cout << "[PASS] " << test.name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "[FAIL] " << test.name << ": " << error.what() << '\n';
        }
    }

    std::cout << passed << "/" << tests.size() << " tests passed\n";
    return passed == tests.size() ? 0 : 1;
}

