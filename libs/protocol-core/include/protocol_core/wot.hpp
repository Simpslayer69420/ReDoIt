#pragma once

#include <cstdint>
#include <map>
#include <span>

#include "protocol_core/types.hpp"

namespace redoit::protocol_core {

struct EndorseEdge {
    Hash32 from{};
    Hash32 to{};
};

struct WotConfig {
    std::uint32_t max_hops = 3;
    double hop_decay = 0.5;
    double max_weight = 1.0;
};

using TrustMap = std::map<Hash32, double>;

/**
 * Computes Capped Web of Trust weights from anchor up to config.max_hops,
 * normalizing outgoing trust by out-degree at each node to prevent Sybil amplification.
 */
[[nodiscard]] TrustMap compute_web_of_trust(
    const Hash32& anchor,
    std::span<const EndorseEdge> edges,
    const WotConfig& config = {});

}  // namespace redoit::protocol_core
