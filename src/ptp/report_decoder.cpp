#include "gesture/ptp/report_decoder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace gesture::ptp {
namespace {

constexpr Usage kTipSwitch{0x0D, 0x42};
constexpr Usage kConfidence{0x0D, 0x47};
constexpr Usage kContactIdentifier{0x0D, 0x51};
constexpr Usage kContactCount{0x0D, 0x54};
constexpr Usage kScanTime{0x0D, 0x56};
constexpr Usage kX{0x01, 0x30};
constexpr Usage kY{0x01, 0x31};

struct AxisReading {
    double normalized{};
    double millimetres{};
};

std::uint32_t readBits(
    std::span<const std::uint8_t> bytes,
    std::uint64_t bitOffset,
    std::uint32_t bitSize) noexcept {

    std::uint32_t value = 0;
    for (std::uint32_t bit = 0; bit < bitSize && bit < 32; ++bit) {
        const auto absoluteBit = bitOffset + bit;
        const auto byteIndex = absoluteBit / 8U;
        const auto bitIndex = absoluteBit % 8U;
        if (byteIndex >= bytes.size()) {
            return value;
        }
        if ((bytes[static_cast<std::size_t>(byteIndex)] & (1U << bitIndex)) != 0) {
            value |= 1U << bit;
        }
    }
    return value;
}

std::int32_t signedValue(std::uint32_t raw, std::uint32_t bitSize, std::int32_t logicalMinimum) noexcept {
    if (logicalMinimum < 0 && bitSize > 0 && bitSize < 32) {
        const auto signBit = 1U << (bitSize - 1U);
        if ((raw & signBit) != 0) {
            raw |= ~((1U << bitSize) - 1U);
        }
    }
    return static_cast<std::int32_t>(raw);
}

double unitToMillimetres(std::int32_t unit, std::int32_t unitExponent) noexcept {
    double baseMillimetres = 1.0;
    switch (unit) {
    case 0x01: baseMillimetres = 1000.0; break; // SI linear: metre.
    case 0x11: baseMillimetres = 10.0; break;   // SI linear: centimetre.
    case 0x13: baseMillimetres = 25.4; break;   // English linear: inch.
    default: return 1.0;
    }
    return baseMillimetres * std::pow(10.0, static_cast<double>(unitExponent));
}

AxisReading axisReading(const ReportField& field, std::int32_t raw) noexcept {
    AxisReading result{};
    const auto logicalSpan =
        static_cast<double>(field.logicalMaximum) - static_cast<double>(field.logicalMinimum);
    if (logicalSpan <= 0.0) {
        return result;
    }
    result.normalized =
        (static_cast<double>(raw) - static_cast<double>(field.logicalMinimum)) / logicalSpan;
    result.normalized = std::clamp(result.normalized, 0.0, 1.0);

    const auto physicalSpan =
        static_cast<double>(field.physicalMaximum) - static_cast<double>(field.physicalMinimum);
    if (physicalSpan > 0.0) {
        result.millimetres =
            physicalSpan * unitToMillimetres(field.unit, field.unitExponent);
    }
    return result;
}

Usage usageForElement(const ReportField& field, std::uint32_t elementIndex) noexcept {
    if (field.usages.empty()) {
        return {};
    }
    if (elementIndex < field.usages.size()) {
        return field.usages[elementIndex];
    }
    return field.usages.back();
}

bool isKnownPtpUsage(Usage usage) noexcept {
    return usage == kTipSwitch || usage == kConfidence ||
        usage == kContactIdentifier || usage == kContactCount ||
        usage == kScanTime || usage == kX || usage == kY;
}

} // namespace

ReportDecoder::ReportDecoder(const Descriptor& descriptor) : descriptor_(descriptor) {}

DecodeResult ReportDecoder::decode(
    std::span<const std::uint8_t> report,
    std::int64_t timestampNs,
    std::uint32_t sequence) const {

    if (!descriptor_.precisionTouchpad) {
        return {std::nullopt, "descriptor is not a precision touchpad"};
    }
    if (report.empty()) {
        return {std::nullopt, "empty HID report"};
    }

    std::uint8_t reportId = 0;
    std::uint64_t payloadBaseBit = 0;
    if (descriptor_.hasReportIds) {
        reportId = report.front();
        payloadBaseBit = 8;
    }

    std::vector<bool> tips;
    std::vector<bool> confidence;
    std::vector<std::uint32_t> contactIds;
    std::vector<AxisReading> xs;
    std::vector<AxisReading> ys;
    std::optional<std::uint32_t> reportedCount;
    std::optional<std::uint32_t> scanTime;
    std::optional<AxisReading> xExtent;
    std::optional<AxisReading> yExtent;

    for (const auto& field : descriptor_.inputFields) {
        if (field.reportId != reportId || field.constant || field.bitSize == 0) {
            continue;
        }

        for (std::uint32_t element = 0; element < field.reportCount; ++element) {
            const auto bitOffset =
                payloadBaseBit + field.bitOffset + static_cast<std::uint64_t>(element) * field.bitSize;
            const auto maxBit = bitOffset + field.bitSize;
            if (maxBit > static_cast<std::uint64_t>(report.size()) * 8U) {
                return {std::nullopt, "HID report shorter than descriptor layout"};
            }

            const auto rawUnsigned = readBits(report, bitOffset, field.bitSize);
            const auto raw = signedValue(rawUnsigned, field.bitSize, field.logicalMinimum);
            const auto usage = usageForElement(field, element);
            if (!isKnownPtpUsage(usage)) {
                continue;
            }

            if (usage == kTipSwitch) {
                tips.push_back(raw != 0);
            } else if (usage == kConfidence) {
                confidence.push_back(raw != 0);
            } else if (usage == kContactIdentifier) {
                contactIds.push_back(rawUnsigned);
            } else if (usage == kX) {
                const auto reading = axisReading(field, raw);
                if (!xExtent && reading.millimetres > 0.0) {
                    xExtent = reading;
                }
                xs.push_back(reading);
            } else if (usage == kY) {
                const auto reading = axisReading(field, raw);
                if (!yExtent && reading.millimetres > 0.0) {
                    yExtent = reading;
                }
                ys.push_back(reading);
            } else if (usage == kContactCount) {
                reportedCount = rawUnsigned;
            } else if (usage == kScanTime) {
                scanTime = rawUnsigned;
            }
        }
    }

    const auto inferredCount = static_cast<std::uint32_t>(
        std::min({tips.size(), confidence.empty() ? tips.size() : confidence.size(),
                  contactIds.size(), xs.size(), ys.size()}));
    const auto contactCount = reportedCount.value_or(inferredCount);
    if (contactCount > kMaxContacts) {
        return {std::nullopt, "report contains more than five contacts"};
    }
    if (contactCount > inferredCount) {
        return {std::nullopt, "report is missing data for a declared contact"};
    }

    ContactFrame frame{};
    frame.timestampNs = timestampNs;
    frame.sequence = sequence;
    frame.reportedContactCount = static_cast<std::uint8_t>(contactCount);
    frame.contactCount = static_cast<std::uint8_t>(contactCount);
    frame.scanTime = static_cast<std::uint16_t>(scanTime.value_or(0));
    frame.panelWidthMm = xExtent ? xExtent->millimetres : 100.0;
    frame.panelHeightMm = yExtent ? yExtent->millimetres : 70.0;

    for (std::uint32_t i = 0; i < contactCount; ++i) {
        Contact contact{};
        contact.id = static_cast<std::uint16_t>(contactIds[i]);
        contact.x = xs[i].normalized;
        contact.y = ys[i].normalized;
        contact.tip = tips[i];
        contact.confidence = confidence.empty() ? true : confidence[i];
        frame.contacts[i] = contact;
    }

    return {frame, {}};
}

} // namespace gesture::ptp

