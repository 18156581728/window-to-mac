#pragma once

#ifdef _KERNEL_MODE
#include <ntddk.h>
#else
#include <Windows.h>
#include <winioctl.h>
#include <cstddef>
#include <cstdint>
#endif

namespace gesture::driver_protocol {

#ifdef _KERNEL_MODE
using PtpUInt8 = UINT8;
using PtpUInt16 = UINT16;
using PtpUInt32 = UINT32;
using PtpUInt64 = UINT64;
using PtpInt32 = INT32;
using PtpSize = SIZE_T;
#else
using PtpUInt8 = std::uint8_t;
using PtpUInt16 = std::uint16_t;
using PtpUInt32 = std::uint32_t;
using PtpUInt64 = std::uint64_t;
using PtpInt32 = std::int32_t;
using PtpSize = std::size_t;
#endif

constexpr PtpUInt32 kProtocolMagic = 0x47505450; // "PTPG" in little endian.
constexpr PtpUInt16 kProtocolVersion = 1;
constexpr int kMaxContacts = 5;
constexpr ULONG kDeviceType = 0x8A31;

constexpr ULONG IOCTL_PTPG_GET_CAPABILITIES =
    CTL_CODE(kDeviceType, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr ULONG IOCTL_PTPG_ARM =
    CTL_CODE(kDeviceType, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr ULONG IOCTL_PTPG_DISARM =
    CTL_CODE(kDeviceType, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr ULONG IOCTL_PTPG_READ_FRAME =
    CTL_CODE(kDeviceType, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr ULONG IOCTL_PTPG_CANCEL_SESSION =
    CTL_CODE(kDeviceType, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr ULONG IOCTL_PTPG_HEARTBEAT =
    CTL_CODE(kDeviceType, 0x805, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr ULONG IOCTL_PTPG_GET_DIAGNOSTICS =
    CTL_CODE(kDeviceType, 0x806, METHOD_BUFFERED, FILE_ANY_ACCESS);

inline constexpr GUID GUID_DEVINTERFACE_PTP_GESTURE = {
    0x927A63E6,
    0x8F8E,
    0x4C63,
    {0xA9, 0xD8, 0x71, 0xE2, 0x26, 0x44, 0x6D, 0x41}};

enum class CapabilityFlags : PtpUInt32 {
    None = 0,
    PrecisionTouchpad = 1U << 0U,
    SupportsFourContacts = 1U << 1U,
    SupportsFiveContacts = 1U << 2U,
    ReportIdPresent = 1U << 3U,
    CustomizationArmed = 1U << 31U
};

constexpr CapabilityFlags operator|(CapabilityFlags left, CapabilityFlags right) noexcept {
    return static_cast<CapabilityFlags>(
        static_cast<PtpUInt32>(left) | static_cast<PtpUInt32>(right));
}

enum class ContactFlags : PtpUInt8 {
    None = 0,
    Tip = 1U << 0U,
    Confidence = 1U << 1U
};

constexpr ContactFlags operator|(ContactFlags left, ContactFlags right) noexcept {
    return static_cast<ContactFlags>(
        static_cast<PtpUInt8>(left) | static_cast<PtpUInt8>(right));
}

enum class SessionFlags : PtpUInt8 {
    None = 0,
    Candidate = 1U << 0U,
    Owned = 1U << 1U,
    Draining = 1U << 2U,
    ServiceLost = 1U << 3U
};

#pragma pack(push, 1)

struct DeviceCapabilities {
    PtpUInt32 magic{kProtocolMagic};
    PtpUInt16 version{kProtocolVersion};
    PtpUInt16 structureSize{static_cast<PtpUInt16>(sizeof(DeviceCapabilities))};
    CapabilityFlags flags{CapabilityFlags::None};
    PtpUInt8 maxContacts{};
    PtpUInt8 reportId{};
    PtpUInt16 panelWidthMicrometres{};
    PtpUInt16 panelHeightMicrometres{};
    PtpUInt32 driverBuild{};
};

struct ArmRequest {
    PtpUInt32 magic{kProtocolMagic};
    PtpUInt16 version{kProtocolVersion};
    PtpUInt16 structureSize{static_cast<PtpUInt16>(sizeof(ArmRequest))};
    PtpUInt64 sessionId{};
    PtpUInt64 policyVersion{};
};

struct DisarmRequest {
    PtpUInt32 magic{kProtocolMagic};
    PtpUInt16 version{kProtocolVersion};
    PtpUInt16 structureSize{static_cast<PtpUInt16>(sizeof(DisarmRequest))};
    PtpUInt64 sessionId{};
};

struct CancelSessionRequest {
    PtpUInt32 magic{kProtocolMagic};
    PtpUInt16 version{kProtocolVersion};
    PtpUInt16 structureSize{static_cast<PtpUInt16>(sizeof(CancelSessionRequest))};
    PtpUInt64 sessionId{};
    PtpUInt32 reason{};
};

struct Heartbeat {
    PtpUInt32 magic{kProtocolMagic};
    PtpUInt16 version{kProtocolVersion};
    PtpUInt16 structureSize{static_cast<PtpUInt16>(sizeof(Heartbeat))};
    PtpUInt64 sessionId{};
    PtpUInt64 policyVersion{};
    PtpUInt64 qpcTimestamp{};
};

struct DriverDiagnostics {
    PtpUInt32 magic{kProtocolMagic};
    PtpUInt16 version{kProtocolVersion};
    PtpUInt16 structureSize{static_cast<PtpUInt16>(sizeof(DriverDiagnostics))};
    PtpUInt32 observedInputReports{};
    PtpUInt32 lastInputReportBytes{};
    PtpUInt32 lastInputStatus{};
    PtpUInt32 fourFingerSessions{};
    PtpUInt32 lastContactCount{};
    PtpUInt32 observedInternalControls{};
    PtpUInt32 observedBulkTransfers{};
    PtpUInt32 lastInternalIoControl{};
    PtpUInt64 armedSessionId{};
    PtpUInt64 policyVersion{};
    PtpUInt8 armed{};
    PtpUInt8 reserved[7]{};
};

struct ContactSample {
    PtpInt32 xMicrometres{};
    PtpInt32 yMicrometres{};
    PtpUInt16 contactId{};
    ContactFlags flags{ContactFlags::None};
    PtpUInt8 reserved{};
};

struct FramePacket {
    PtpUInt32 magic{kProtocolMagic};
    PtpUInt16 version{kProtocolVersion};
    PtpUInt16 structureSize{static_cast<PtpUInt16>(sizeof(FramePacket))};
    PtpUInt32 sequence{};
    PtpUInt32 frameFlags{};
    PtpUInt64 qpcTimestamp{};
    PtpUInt64 scanTicks{};
    SessionFlags sessionFlags{SessionFlags::None};
    PtpUInt8 contactCount{};
    PtpUInt8 reportId{};
    PtpUInt8 reserved[5]{};
    ContactSample contacts[kMaxContacts]{};
};

#pragma pack(pop)

static_assert(sizeof(ContactSample) == 12);
static_assert(sizeof(FramePacket) == 100);
static_assert(sizeof(DriverDiagnostics) == 64);

} // namespace gesture::driver_protocol

