#include "protocol_core/ranking.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <vector>

namespace redoit::protocol_core {

std::uint64_t median_relay_timestamp(std::span<const std::uint64_t> relay_timestamps) {
    if (relay_timestamps.empty()) {
        return 0ULL;
    }

    std::vector<std::uint64_t> sorted(relay_timestamps.begin(), relay_timestamps.end());
    std::sort(sorted.begin(), sorted.end());

    const std::size_t n = sorted.size();
    if ((n % 2U) == 1U) {
        return sorted[n / 2U];
    }

    const std::uint64_t low = sorted[(n / 2U) - 1U];
    const std::uint64_t high = sorted[n / 2U];
    return low + (high - low) / 2ULL;
}

double compute_weighted_score(
    const Hash32& post_id,
    std::span<const VoteRecord> votes,
    const TrustMap& trust_weights) {
    std::map<Hash32, VoteRecord> latest_by_author;
    for (const auto& vote : votes) {
        if (vote.post_id != post_id) {
            continue;
        }
        auto it = latest_by_author.find(vote.author_id);
        if (it == latest_by_author.end()) {
            latest_by_author.emplace(vote.author_id, vote);
        } else if (std::tie(vote.timestamp, vote.event_id) >
                   std::tie(it->second.timestamp, it->second.event_id)) {
            it->second = vote;
        }
    }

    double sum = 0.0;
    for (const auto& [author_id, vote] : latest_by_author) {
        const auto weight_it = trust_weights.find(author_id);
        if (weight_it == trust_weights.end() || weight_it->second <= 0.0) {
            continue;
        }

        double sign = 0.0;
        if (vote.value > 0) {
            sign = 1.0;
        } else if (vote.value < 0) {
            sign = -1.0;
        }
        sum += weight_it->second * sign;
    }
    return sum;
}

double compute_hot_score(
    double weighted_score,
    std::uint64_t effective_timestamp,
    const RankingConfig& config) {
    const double abs_score = std::abs(weighted_score);
    const double order = std::log10(std::max(abs_score, 1.0));

    double sign = 0.0;
    if (weighted_score > 0.0) {
        sign = 1.0;
    } else if (weighted_score < 0.0) {
        sign = -1.0;
    }

    const double time_delta =
        static_cast<double>(effective_timestamp) - static_cast<double>(config.epoch_seconds);
    const double recency =
        config.decay_tau_seconds > 0.0 ? (time_delta / config.decay_tau_seconds) : 0.0;

    return (order * sign) + recency;
}

}  // namespace redoit::protocol_core
