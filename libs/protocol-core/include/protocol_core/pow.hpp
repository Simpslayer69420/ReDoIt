#pragma once

#include <cstdint>

#include "protocol_core/event.hpp"
#include "protocol_core/types.hpp"

namespace redoit::protocol_core {

struct MineResult {
    bool found = false;
    std::uint64_t nonce = 0;
    Hash32 event_id{};
};

/**
 * Counts the number of leading zero bits in a 256-bit SHA-256 digest.
 */
[[nodiscard]] std::uint32_t count_leading_zero_bits(const Hash32& hash) noexcept;

/**
 * Constant-time check that hash has at least difficulty_bits leading zero bits.
 * Returns false if difficulty_bits > 256.
 */
[[nodiscard]] bool meets_pow_difficulty(const Hash32& hash, std::uint32_t difficulty_bits) noexcept;

/**
 * Verifies that compute_event_id(event) satisfies difficulty_bits leading zero bits.
 */
[[nodiscard]] bool verify_event_pow(const Event& event, std::uint32_t difficulty_bits);

/**
 * Mines a Proof-of-Work nonce using num_threads workers (0 = hardware concurrency),
 * updating event.nonce when found.
 */
[[nodiscard]] MineResult mine_pow(
    Event& event,
    std::uint32_t difficulty_bits,
    std::uint32_t num_threads = 0,
    std::uint64_t start_nonce = 0);

}  // namespace redoit::protocol_core
