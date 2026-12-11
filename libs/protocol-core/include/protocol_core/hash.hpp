#pragma once

#include <cstddef>
#include <span>

#include "protocol_core/event.hpp"
#include "protocol_core/types.hpp"

namespace redoit::protocol_core {

/**
 * Computes the SHA-256 digest of an arbitrary byte span.
 */
[[nodiscard]] Hash32 sha256(std::span<const std::byte> data);

/**
 * Computes ID(E) = SHA-256(encode_event_unsigned(E)).
 */
[[nodiscard]] Hash32 compute_event_id(const Event& event);

}  // namespace redoit::protocol_core
