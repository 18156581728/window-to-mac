#pragma once

#include <Windows.h>
#include <winioctl.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace gesture::driver_protocol {

constexpr std::uint32_t kProtocolMagic = 0x47505450; // "PTPG" in little endian.
constexpr std::uint16_t kProtocolVersion = 1;
constexpr std::size_t kMaxContacts = 5;
constexpr ULONG kDeviceType = 0x8A31;

constexpr DWORD IOCTL_PTPG_GET_CAPABILITIES =
    CTL_CODE(kDeviceType, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr DWORD IOCTL_PTPG_ARM =
    CTL_CODE(kDeviceType, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr DWORD IOCTL_PTPG_DISARM =
    CTL_CODE(kDeviceType, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr DWORD IOCTL_PTPG_READ_FRAME =
    CTL_CODE(kDeviceType, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr DWORD IOCTL_PTPG_CANCEL_SESSION =
    CTL_CODE(kDeviceType, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS);
constexpr DWORD IOCTL_PTPG_HEARTBEAT =
    CTL_CODE(kDeviceType, 0x805, METHOD_BUFFERED, FILE_ANY_ACCESS);

enum class CapabilityFlags : std::uint32_t {
    None = 0,
    PrecisionTouchpad = 1U << 0U,
    SupportsFourContacts = 1U << 1U,
    SupportsFiveContacts = 1U << 2U,
    ReportIdPresent = 1U << 3U,
    CustomizationArmed = 1U << 31U
};

constexpr CapabilityFlags operator|(CapabilityFlags left, CapabilityFlags right) noexcept {
    return static_cast<CapabilityFlags>(
        static_cast<std::uint32_t>(left) | static_cast<std::uint32_t>(right));
}

enum class ContactFlags : std::uint8_t {
    None = 0,
    Tip = 1U << 0U,
    Confidence = 1U << 1U
};

enum class SessionFlags : std::uint8_t {
    None = 0,
    Candidate = 1U << 0U,
    Owned = 1U << 1U,
    Draining = 1U << 2U,
    ServiceLost = 1U << 3U
};

#pragma pack(push, 1)

struct DeviceCapabilities {
    std::uint32_t magic{kProtocolMagic};
    std::uint16_t version{kProtocolVersion};
    std::uint16_t structureSize{sizeof(DeviceCapabilities)};
    CapabilityFlags flags{CapabilityFlags::None};
    std::uint8_t maxContacts{};
    std::uint8_t reportId{};
    std::uint16_t panelWidthMicrometres{};
    std::uint16_t panelHeightMicrometres{};
    std::uint32_t driverBuild{};
};

struct ArmRequest {
    std::uint32_t magic{kProtocolMagic};
    std::uint16_t version{kProtocolVersion};
    std::uint16_t structureSize{sizeof(ArmRequest)};
    std::uint64_t sessionId{};
    std::uint64_t policyVersion{};
};

struct DisarmRequest {
    std::uint32_t magic{kProtocolMagic};
    std::uint16_t version{kProtocolVersion};
    std::uint16_t structureSize{sizeof(DisarmRequest)};
    std::uint64_t sessionId{};
};

struct CancelSessionRequest {
    std::uint32_t magic{kProtocolMagic};
    std::uint16_t version{kProtocolVersion};
    std::uint16_t structureSize{sizeof(CancelSessionRequest)};
    std::uint64_t sessionId{};
    std::uint32_t reason{};
};

struct Heartbeat {
    std::uint32_t magic{kProtocolMagic};
    std::uint16_t version{kProtocolVersion};
    std::uint16_t structureSize{sizeof(Heartbeat)};
    std::uint64_t sessionId{};
    std::uint64_t policyVersion{};
    std::uint64_t qpcTimestamp{};
};

struct ContactSample {
    std::int32_t xMicrometres{};
    std::int32_t yMicrometres{};
    std::uint16_t contactId{};
    ContactFlags flags{ContactFlags::None};
    std::uint8_t reserved{};
};

struct FramePacket {
    std::uint32_t magic{kProtocolMagic};
    std::uint16_t version{kProtocolVersion};
    std::uint16_t structureSize{sizeof(FramePacket)};
    std::uint32_t sequence{};
    std::uint32_t frameFlags{};
    std::uint64_t qpcTimestamp{};
    std::uint64_t scanTicks{};
    SessionFlags sessionFlags{SessionFlags::None};
    std::uint8_t contactCount{};
    std::uint8_t reportId{};
    std::uint8_t reserved[5]{};
    std::array<ContactSample, kMaxContacts> contacts{};
};

#pragma pack(pop)

static_assert(std::is_standard_layout_v<FramePacket>);
static_assert(std::is_trivially_copyable_v<FramePacket>);
static_assert(sizeof(ContactSample) == 12);
static_assert(sizeof(FramePacket) == 100);

} // namespace gesture::driver_protocol

