#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "protocol_core/types.hpp"
#include "protocol_core/version.hpp"

namespace redoit::protocol_core {

/**
 * Canonical Event matching DESIGN.md Section 2.1 CDDL specification (keys 0..9).
 */
struct Event {
    std::uint32_t version = kProtocolVersion;
    EventType type = EventType::Post;
    Hash32 author_id{};
    Hash32 subkey_fp{};
    std::optional<Hash32> community_id;
    std::optional<Hash32> parent_id;
    std::uint64_t t_client = 0;
    std::vector<std::byte> payload;
    std::uint64_t nonce = 0;
    std::vector<std::byte> signature;

    bool operator==(const Event&) const = default;
};

}  // namespace redoit::protocol_core
