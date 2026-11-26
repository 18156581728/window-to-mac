#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace gesture {

constexpr std::size_t kMaxContacts = 5;

struct Contact {
    std::uint16_t id{};
    double x{}; // Normalized [0, 1] across the physical panel.
    double y{}; // Normalized [0, 1] across the physical panel.
    bool tip{};
    bool confidence{true};
};

struct ContactFrame {
    std::int64_t timestampNs{};
    std::uint32_t sequence{};
    std::uint8_t reportedContactCount{};
    std::uint8_t contactCount{};
    std::uint16_t scanTime{};
    double panelWidthMm{100.0};
    double panelHeightMm{70.0};
    std::array<Contact, kMaxContacts> contacts{};
};

struct Point {
    double x{};
    double y{};
};

[[nodiscard]] std::uint8_t activeContactCount(const ContactFrame& frame) noexcept;
[[nodiscard]] std::optional<Point> activeCentroid(const ContactFrame& frame) noexcept;

enum class GesturePhase {
    Idle,
    Candidate,
    Tracking,
    Completed,
    Cancelled
};

enum class GestureAxis {
    None,
    Horizontal,
    Vertical
};

enum class GestureCommand {
    PreviousPage,
    NextPage,
    ShowOverview,
    ShowAppExpose
};

enum class CancelReason {
    None,
    NoDirection,
    NoMovement,
    PageBoundary,
    CandidateTimeout,
    InputTimeout
};

} // namespace gesture

