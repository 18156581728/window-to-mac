#include "gesture/ptp/synaptics_report.hpp"

namespace gesture::ptp {
namespace {

constexpr PtpSize kContactRecordBytes = 5;
constexpr PtpSize kContactCountOffset = 28;

PtpUInt16 ReadLittleEndian16(const PtpUInt8* bytes) noexcept {
    return static_cast<PtpUInt16>(bytes[0]) |
        (static_cast<PtpUInt16>(bytes[1]) << 8U);
}

} // namespace

bool decodeSynapticsPtpReport(
    const PtpUInt8* report,
    PtpSize reportLength,
    SynapticsFrame& frame) noexcept {

    if (!report ||
        reportLength != kSynapticsPtpReportLength ||
        report[0] != kSynapticsPtpReportId) {
        return false;
    }

    frame = {};
    frame.reportedContactCount = report[kContactCountOffset];
    frame.scanTime = ReadLittleEndian16(report + 26);
    if (frame.reportedContactCount > kSynapticsMaxContacts) {
        return false;
    }

    PtpUInt8 activeCount = 0;
    for (int index = 0; index < kSynapticsMaxContacts; ++index) {
        const auto* record = report + 1 + index * kContactRecordBytes;
        const auto flags = record[0];
        auto& contact = frame.contacts[index];
        contact.id = static_cast<PtpUInt16>((flags >> 2U) & 0x07U);
        contact.rawX = ReadLittleEndian16(record + 1);
        contact.rawY = ReadLittleEndian16(record + 3);
        contact.tip = (flags & 0x01U) != 0;
        contact.confidence = (flags & 0x02U) != 0;
        if (contact.tip && contact.confidence) {
            ++activeCount;
        }
    }
    frame.activeContactCount = activeCount;
    return true;
}

void suppressSynapticsPtpContacts(
    PtpUInt8* report,
    PtpSize reportLength) noexcept {

    if (!report ||
        reportLength != kSynapticsPtpReportLength ||
        report[0] != kSynapticsPtpReportId) {
        return;
    }

    for (int index = 0; index < kSynapticsMaxContacts; ++index) {
        report[1 + index * kContactRecordBytes] &= ~0x01U;
    }
    report[kContactCountOffset] = 0;
}

} // namespace gesture::ptp

