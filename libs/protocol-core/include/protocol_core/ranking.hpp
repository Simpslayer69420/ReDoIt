#pragma once

#include <cstdint>
#include <span>

#include "protocol_core/types.hpp"
#include "protocol_core/wot.hpp"

namespace redoit::protocol_core {

struct VoteRecord {
    Hash32 post_id{};
    Hash32 author_id{};
    Hash32 event_id{};
    std::uint64_t timestamp = 0;
    std::int8_t value = 0;  // +1 upvote, -1 downvote, 0 cancel
};

struct RankingConfig {
    std::uint64_t epoch_seconds = 1704067200ULL;  // 2024-01-01T00:00:00Z
    double decay_tau_seconds = 45000.0;           // 12.5 hours
};

/**
 * Computes the median relay ingestion timestamp across queried relays (0 if empty).
 */
[[nodiscard]] std::uint64_t median_relay_timestamp(std::span<const std::uint64_t> relay_timestamps);

/**
 * Deduplicates votes for post_id by author_id (retaining the latest vote) and
 * computes the Web-of-Trust weighted vote sum S(p).
 */
[[nodiscard]] double compute_weighted_score(
    const Hash32& post_id,
    std::span<const VoteRecord> votes,
    const TrustMap& trust_weights);

/**
 * Computes Hot(p) = log10(max(|S(p)|, 1)) * sgn(S(p)) + (t_eff - t_0) / tau.
 */
[[nodiscard]] double compute_hot_score(
    double weighted_score,
    std::uint64_t effective_timestamp,
    const RankingConfig& config = {});

}  // namespace redoit::protocol_core
