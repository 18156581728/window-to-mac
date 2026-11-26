#include "gesture/ptp/hid_descriptor.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <map>
#include <utility>

namespace gesture::ptp {
namespace {

constexpr std::uint16_t kDigitizerPage = 0x0D;
constexpr std::uint16_t kGenericDesktopPage = 0x01;
constexpr std::uint16_t kTouchPadUsage = 0x05;
constexpr std::uint16_t kContactCountMaximumUsage = 0x55;
constexpr std::uint16_t kTipSwitch = 0x42;
constexpr std::uint16_t kScanTime = 0x56;
constexpr std::uint16_t kContactCount = 0x54;
constexpr std::uint16_t kContactIdentifier = 0x51;
constexpr std::uint16_t kX = 0x30;
constexpr std::uint16_t kY = 0x31;

struct GlobalState {
    std::uint16_t usagePage{};
    std::int32_t logicalMinimum{};
    std::int32_t logicalMaximum{};
    std::int32_t physicalMinimum{};
    std::int32_t physicalMaximum{};
    std::int32_t unit{};
    std::int32_t unitExponent{};
    std::uint32_t reportSize{};
    std::uint32_t reportCount{};
    std::uint8_t reportId{};
};

struct Collection {
    std::uint8_t type{};
    Usage usage{};
};

struct LocalState {
    std::vector<Usage> usages;
    std::optional<Usage> usageMinimum;
    std::optional<Usage> usageMaximum;

    void clear() noexcept {
        usages.clear();
        usageMinimum.reset();
        usageMaximum.reset();
    }
};

std::uint32_t readUnsigned(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t result = 0;
    for (std::size_t i = 0; i < size && i < sizeof(result); ++i) {
        result |= static_cast<std::uint32_t>(data[i]) << (i * 8U);
    }
    return result;
}

std::int32_t readSigned(const std::uint8_t* data, std::size_t size) noexcept {
    if (size == 0 || size > 4) {
        return 0;
    }
    auto value = readUnsigned(data, size);
    if (size < 4 && (value & (1U << (size * 8U - 1U)))) {
        value |= ~((1U << (size * 8U)) - 1U);
    }
    return static_cast<std::int32_t>(value);
}

Usage decodeUsage(std::uint16_t defaultPage, std::uint32_t raw) noexcept {
    if (raw <= 0xFFFFU) {
        return Usage{defaultPage, static_cast<std::uint16_t>(raw)};
    }
    return Usage{
        static_cast<std::uint16_t>(raw >> 16U),
        static_cast<std::uint16_t>(raw & 0xFFFFU)};
}

void addUsage(LocalState& local, Usage usage) {
    if (usage.id == 0) {
        return;
    }
    if (std::find(local.usages.begin(), local.usages.end(), usage) == local.usages.end()) {
        local.usages.push_back(usage);
    }
}

std::vector<Usage> resolvedUsages(const LocalState& local, std::uint32_t reportCount) {
    std::vector<Usage> result = local.usages;
    if (local.usageMinimum && local.usageMaximum &&
        local.usageMinimum->page == local.usageMaximum->page &&
        local.usageMinimum->id <= local.usageMaximum->id) {
        const auto count = static_cast<std::uint32_t>(
            local.usageMaximum->id - local.usageMinimum->id + 1U);
        for (std::uint32_t i = 0; i < std::min(count, 64U); ++i) {
            const Usage usage{
                local.usageMinimum->page,
                static_cast<std::uint16_t>(local.usageMinimum->id + i)};
            if (std::find(result.begin(), result.end(), usage) == result.end()) {
                result.push_back(usage);
            }
        }
    }

    if (result.empty() || reportCount == 0) {
        return result;
    }

    if (result.size() > reportCount) {
        result.resize(reportCount);
    }
    return result;
}

bool isPrecisionTouchpadApplication(const std::vector<Collection>& collections) noexcept {
    return !collections.empty() &&
        collections.front().type == 0x01 &&
        collections.front().usage == Usage{kDigitizerPage, kTouchPadUsage};
}

bool fieldMatchesUsage(const ReportField& field, Usage usage) noexcept {
    return hasUsage(field, usage);
}

} // namespace

bool hasUsage(const ReportField& field, Usage usage) noexcept {
    return std::find(field.usages.begin(), field.usages.end(), usage) != field.usages.end();
}

ParseResult DescriptorParser::parse(std::span<const std::uint8_t> bytes) {
    Descriptor descriptor{};
    GlobalState global{};
    LocalState local{};
    std::vector<GlobalState> globalStack;
    std::vector<Collection> collectionStack;
    std::map<std::uint8_t, std::uint32_t> reportBitOffsets;
    std::uint8_t inferredTipSlots = 0;
    std::uint8_t declaredMaxContacts = 0;

    std::size_t pos = 0;
    while (pos < bytes.size()) {
        const auto prefix = bytes[pos++];
        if (prefix == 0xFE) {
            if (pos + 2 > bytes.size()) {
                return {std::nullopt, "truncated HID long item"};
            }
            const auto dataSize = bytes[pos++];
            ++pos; // Long item tag.
            if (pos + dataSize > bytes.size()) {
                return {std::nullopt, "truncated HID long item payload"};
            }
            pos += dataSize;
            local.clear();
            continue;
        }

        const auto declaredSize = static_cast<std::size_t>(prefix & 0x03U);
        const auto itemSize = declaredSize == 3U ? 4U : declaredSize;
        const auto type = static_cast<std::uint8_t>((prefix >> 2U) & 0x03U);
        const auto tag = static_cast<std::uint8_t>(prefix >> 4U);
        if (pos + itemSize > bytes.size()) {
            return {std::nullopt, "truncated HID short item"};
        }
        const auto* data = bytes.data() + pos;
        const auto unsignedValue = readUnsigned(data, itemSize);
        const auto signedValue = readSigned(data, itemSize);
        pos += itemSize;

        if (type == 1) {
            switch (tag) {
            case 0x0: global.usagePage = static_cast<std::uint16_t>(unsignedValue); break;
            case 0x1: global.logicalMinimum = signedValue; break;
            case 0x2: global.logicalMaximum = signedValue; break;
            case 0x3: global.physicalMinimum = signedValue; break;
            case 0x4: global.physicalMaximum = signedValue; break;
            case 0x5: global.unitExponent = signedValue; break;
            case 0x6: global.unit = signedValue; break;
            case 0x7: global.reportSize = unsignedValue; break;
            case 0x8: global.reportId = static_cast<std::uint8_t>(unsignedValue); break;
            case 0x9: global.reportCount = unsignedValue; break;
            case 0xA: globalStack.push_back(global); break;
            case 0xB:
                if (!globalStack.empty()) {
                    global = globalStack.back();
                    globalStack.pop_back();
                }
                break;
            default:
                break;
            }
            continue;
        }

        if (type == 2) {
            switch (tag) {
            case 0x0:
                addUsage(local, decodeUsage(global.usagePage, unsignedValue));
                break;
            case 0x1:
                local.usageMinimum = decodeUsage(global.usagePage, unsignedValue);
                break;
            case 0x2:
                local.usageMaximum = decodeUsage(global.usagePage, unsignedValue);
                break;
            default:
                break;
            }
            continue;
        }

        if (type != 0) {
            local.clear();
            continue;
        }

        switch (tag) {
        case 0x8:
        case 0x9:
        case 0xB: {
            const auto kind = tag == 0x8 ? FieldKind::Input :
                (tag == 0x9 ? FieldKind::Output : FieldKind::Feature);
            const auto isConstant = (unsignedValue & 0x01U) != 0;
            const auto isVariable = (unsignedValue & 0x02U) != 0;
            const auto bitOffset = reportBitOffsets[global.reportId];
            const auto bits = static_cast<std::uint64_t>(global.reportSize) * global.reportCount;
            if (bits > std::numeric_limits<std::uint32_t>::max()) {
                return {std::nullopt, "HID report field is too large"};
            }
            reportBitOffsets[global.reportId] += static_cast<std::uint32_t>(bits);

            ReportField field{};
            field.kind = kind;
            field.reportId = global.reportId;
            field.bitOffset = bitOffset;
            field.bitSize = global.reportSize;
            field.reportCount = global.reportCount;
            field.logicalMinimum = global.logicalMinimum;
            field.logicalMaximum = global.logicalMaximum;
            field.physicalMinimum = global.physicalMinimum;
            field.physicalMaximum = global.physicalMaximum;
            field.unit = global.unit;
            field.unitExponent = global.unitExponent;
            field.constant = isConstant;
            field.variable = isVariable;
            field.usages = resolvedUsages(local, global.reportCount);

            if (isPrecisionTouchpadApplication(collectionStack) &&
                fieldMatchesUsage(field, Usage{kDigitizerPage, kTipSwitch})) {
                inferredTipSlots = static_cast<std::uint8_t>(
                    std::min<std::uint32_t>(5, std::max<std::uint32_t>(global.reportCount, inferredTipSlots)));
            }
            if (fieldMatchesUsage(field, Usage{kDigitizerPage, kContactCountMaximumUsage}) &&
                global.logicalMaximum > 0) {
                declaredMaxContacts = static_cast<std::uint8_t>(
                    std::min<std::int32_t>(15, global.logicalMaximum));
            }

            if (kind == FieldKind::Input) {
                descriptor.inputFields.push_back(std::move(field));
            } else if (kind == FieldKind::Output) {
                descriptor.outputFields.push_back(std::move(field));
            } else {
                descriptor.featureFields.push_back(std::move(field));
            }
            break;
        }
        case 0xA:
            collectionStack.push_back(Collection{
                static_cast<std::uint8_t>(unsignedValue),
                local.usages.empty() ? Usage{} : local.usages.front()});
            break;
        case 0xC:
            if (collectionStack.empty()) {
                return {std::nullopt, "HID EndCollection without Collection"};
            }
            collectionStack.pop_back();
            break;
        default:
            break;
        }
        local.clear();
    }

    descriptor.precisionTouchpad = !descriptor.inputFields.empty() &&
        std::any_of(descriptor.inputFields.begin(), descriptor.inputFields.end(), [](const ReportField& field) {
            return fieldMatchesUsage(field, Usage{kDigitizerPage, kContactIdentifier}) &&
                (fieldMatchesUsage(field, Usage{kGenericDesktopPage, kX}) ||
                 std::any_of(field.usages.begin(), field.usages.end(), [](Usage usage) {
                     return usage == Usage{kGenericDesktopPage, kY};
                 })) &&
                fieldMatchesUsage(field, Usage{kDigitizerPage, kTipSwitch});
        });

    // The sample descriptor distributes PTP usages over several fields. This
    // second check recognizes a valid collection even when no single field
    // contains all of the required usages.
    if (!descriptor.precisionTouchpad) {
        bool hasContact = false;
        bool hasX = false;
        bool hasY = false;
        bool hasTip = false;
        bool hasCount = false;
        bool hasScanTime = false;
        for (const auto& field : descriptor.inputFields) {
            hasContact = hasContact || fieldMatchesUsage(field, Usage{kDigitizerPage, kContactIdentifier});
            hasX = hasX || fieldMatchesUsage(field, Usage{kGenericDesktopPage, kX});
            hasY = hasY || fieldMatchesUsage(field, Usage{kGenericDesktopPage, kY});
            hasTip = hasTip || fieldMatchesUsage(field, Usage{kDigitizerPage, kTipSwitch});
            hasCount = hasCount || fieldMatchesUsage(field, Usage{kDigitizerPage, kContactCount});
            hasScanTime = hasScanTime || fieldMatchesUsage(field, Usage{kDigitizerPage, kScanTime});
        }
        descriptor.precisionTouchpad =
            hasContact && hasX && hasY && hasTip && hasCount && hasScanTime;
    }

    for (const auto& field : descriptor.inputFields) {
        descriptor.reportIds.push_back(field.reportId);
    }
    for (const auto& field : descriptor.featureFields) {
        descriptor.reportIds.push_back(field.reportId);
    }
    std::sort(descriptor.reportIds.begin(), descriptor.reportIds.end());
    descriptor.reportIds.erase(
        std::unique(descriptor.reportIds.begin(), descriptor.reportIds.end()),
        descriptor.reportIds.end());
    descriptor.hasReportIds = !descriptor.reportIds.empty() &&
        std::any_of(descriptor.reportIds.begin(), descriptor.reportIds.end(), [](std::uint8_t id) {
            return id != 0;
        });

    descriptor.maxContacts = std::max(declaredMaxContacts, inferredTipSlots);
    if (descriptor.maxContacts == 0) {
        descriptor.maxContacts = 5;
    }

    return {descriptor, {}};
}

} // namespace gesture::ptp

