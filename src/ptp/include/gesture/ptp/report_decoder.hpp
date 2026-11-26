#pragma once

#include "gesture/ptp/hid_descriptor.hpp"
#include "gesture/types.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace gesture::ptp {

struct DecodeResult {
    std::optional<ContactFrame> frame;
    std::string error;

    [[nodiscard]] explicit operator bool() const noexcept {
        return frame.has_value();
    }
};

class ReportDecoder {
public:
    explicit ReportDecoder(const Descriptor& descriptor);

    [[nodiscard]] DecodeResult decode(
        std::span<const std::uint8_t> report,
        std::int64_t timestampNs,
        std::uint32_t sequence = 0) const;

private:
    const Descriptor& descriptor_;
};

} // namespace gesture::ptp

