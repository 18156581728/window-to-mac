#pragma once

#include "gesture/driver_protocol.hpp"

namespace gesture::ptp {

using driver_protocol::PtpSize;
using driver_protocol::PtpUInt8;
using driver_protocol::PtpUInt16;

constexpr PtpUInt8 kSynapticsPtpReportId = 3;
constexpr PtpSize kSynapticsPtpReportLength = 30;
constexpr int kSynapticsMaxContacts = 5;

struct SynapticsContact {
    PtpUInt16 id{};
    PtpUInt16 rawX{};
    PtpUInt16 rawY{};
    bool tip{};
    bool confidence{};
};

struct SynapticsFrame {
    PtpUInt8 reportedContactCount{};
    PtpUInt8 activeContactCount{};
    PtpUInt16 scanTime{};
    SynapticsContact contacts[kSynapticsMaxContacts]{};
};

[[nodiscard]] bool decodeSynapticsPtpReport(
    const PtpUInt8* report,
    PtpSize reportLength,
    SynapticsFrame& frame) noexcept;

void suppressSynapticsPtpContacts(
    PtpUInt8* report,
    PtpSize reportLength) noexcept;

} // namespace gesture::ptp

