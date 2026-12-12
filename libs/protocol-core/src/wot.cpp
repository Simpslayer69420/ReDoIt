#include "protocol_core/wot.hpp"

#include <algorithm>
#include <set>

namespace redoit::protocol_core {

TrustMap compute_web_of_trust(
    const Hash32& anchor,
    std::span<const EndorseEdge> edges,
    const WotConfig& config) {
    TrustMap weights;
    if (config.max_weight <= 0.0) {
        return weights;
    }

    std::map<Hash32, std::set<Hash32>> adjacency;
    for (const auto& edge : edges) {
        if (edge.from == edge.to) {
            continue;
        }
        adjacency[edge.from].insert(edge.to);
    }

    weights[anchor] = std::min(1.0, config.max_weight);

    TrustMap current_layer;
    current_layer[anchor] = 1.0;

    for (std::uint32_t hop = 0; hop < config.max_hops; ++hop) {
        TrustMap next_layer;
        for (const auto& [node, weight] : current_layer) {
            const auto adj_it = adjacency.find(node);
            if (adj_it == adjacency.end() || adj_it->second.empty()) {
                continue;
            }
            const auto out_degree = static_cast<double>(adj_it->second.size());
            const double share = (weight * config.hop_decay) / out_degree;
            if (share <= 0.0) {
                continue;
            }
            for (const auto& target : adj_it->second) {
                if (target == anchor) {
                    continue;
                }
                next_layer[target] += share;
            }
        }

        if (next_layer.empty()) {
            break;
        }

        for (const auto& [target, added] : next_layer) {
            weights[target] = std::min(config.max_weight, weights[target] + added);
        }
        current_layer = std::move(next_layer);
    }

    return weights;
}

}  // namespace redoit::protocol_core
