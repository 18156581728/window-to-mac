#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace gesture::ptp {

struct Usage {
    std::uint16_t page{};
    std::uint16_t id{};

    friend bool operator==(const Usage&, const Usage&) = default;
};

enum class FieldKind {
    Input,
    Output,
    Feature
};

struct ReportField {
    FieldKind kind{FieldKind::Input};
    std::uint8_t reportId{};
    std::uint32_t bitOffset{};
    std::uint32_t bitSize{};
    std::uint32_t reportCount{};
    std::int32_t logicalMinimum{};
    std::int32_t logicalMaximum{};
    std::int32_t physicalMinimum{};
    std::int32_t physicalMaximum{};
    std::int32_t unit{};
    std::int32_t unitExponent{};
    bool constant{};
    bool variable{};
    std::vector<Usage> usages;
};

struct Descriptor {
    bool precisionTouchpad{};
    bool hasReportIds{};
    std::uint8_t maxContacts{};
    std::vector<std::uint8_t> reportIds;
    std::vector<ReportField> inputFields;
    std::vector<ReportField> outputFields;
    std::vector<ReportField> featureFields;
};

struct ParseResult {
    std::optional<Descriptor> descriptor;
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept {
        return descriptor.has_value();
    }
};

class DescriptorParser {
public:
    [[nodiscard]] static ParseResult parse(std::span<const std::uint8_t> bytes);
};

[[nodiscard]] bool hasUsage(const ReportField& field, Usage usage) noexcept;

} // namespace gesture::ptp

