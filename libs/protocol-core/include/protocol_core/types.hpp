#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace redoit::protocol_core {

using Hash32 = std::array<std::byte, 32>;

inline constexpr std::size_t kMaxEventWireBytes = 65536;
inline constexpr std::size_t kMaxPayloadBytes = 65536;

enum class EventType : std::uint8_t {
    Post = 1,
    Comment = 2,
    Vote = 3,
    Edit = 4,
    Tombstone = 5,
    Endorse = 6,
    ModAction = 7,
    RelayList = 8,
    Delegation = 9,
    Revocation = 10,
};

/**
 * Returns true if raw integer value corresponds to a defined EventType.
 */
[[nodiscard]] constexpr bool is_valid_event_type(std::uint64_t raw) noexcept {
    return raw >= static_cast<std::uint64_t>(EventType::Post) &&
           raw <= static_cast<std::uint64_t>(EventType::Revocation);
}

/**
 * Returns true for structural events exempt from time-based retention pruning.
 */
[[nodiscard]] constexpr bool is_structural_event_type(EventType type) noexcept {
    return type == EventType::ModAction ||
           type == EventType::RelayList ||
           type == EventType::Delegation ||
           type == EventType::Revocation;
}

/**
 * Encodes raw bytes as lowercase hexadecimal.
 */
[[nodiscard]] std::string to_hex(std::span<const std::byte> bytes);

/**
 * Decodes a hexadecimal string into raw bytes, returning std::nullopt on invalid input.
 */
[[nodiscard]] std::optional<std::vector<std::byte>> from_hex(std::string_view hex);

}  // namespace redoit::protocol_core
