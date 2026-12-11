#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol_core/ranking.hpp"
#include "protocol_core/types.hpp"
#include "protocol_core/wot.hpp"

namespace {

using redoit::protocol_core::EndorseEdge;
using redoit::protocol_core::Hash32;
using redoit::protocol_core::RankingConfig;
using redoit::protocol_core::VoteRecord;
using redoit::protocol_core::WotConfig;

Hash32 make_id(std::uint32_t idx) {
    Hash32 id{};
    id[0] = static_cast<std::byte>((idx >> 24U) & 0xFFU);
    id[1] = static_cast<std::byte>((idx >> 16U) & 0xFFU);
    id[2] = static_cast<std::byte>((idx >> 8U) & 0xFFU);
    id[3] = static_cast<std::byte>(idx & 0xFFU);
    return id;
}

TEST(WotAndRankingTest, MultiHopDecayAndCap) {
    const Hash32 root = make_id(1);
    const Hash32 a = make_id(2);
    const Hash32 b = make_id(3);
    const Hash32 c = make_id(4);
    const Hash32 d = make_id(5);

    const std::vector<EndorseEdge> edges{
        {root, a},
        {root, a},  // duplicate edge must be deduplicated
        {root, root},  // self-loop ignored
        {a, b},
        {b, c},
        {c, d},  // 4th hop beyond d_max = 3
    };

    const WotConfig cfg{.max_hops = 3U, .hop_decay = 0.5, .max_weight = 1.0};
    const auto trust = redoit::protocol_core::compute_web_of_trust(root, edges, cfg);

    EXPECT_DOUBLE_EQ(trust.at(root), 1.0);
    EXPECT_DOUBLE_EQ(trust.at(a), 0.5);
    EXPECT_DOUBLE_EQ(trust.at(b), 0.25);
    EXPECT_DOUBLE_EQ(trust.at(c), 0.125);
    EXPECT_EQ(trust.find(d), trust.end());
}

TEST(WotAndRankingTest, TenThousandSybilKeysGainZeroAmplification) {
    const Hash32 root = make_id(1);
    const Hash32 compromised = make_id(2);
    const Hash32 post_id = make_id(999);

    std::vector<EndorseEdge> edges{{root, compromised}};
    std::vector<VoteRecord> sybil_votes;
    sybil_votes.reserve(10000);

    for (std::uint32_t i = 0; i < 10000U; ++i) {
        const Hash32 sybil = make_id(10000U + i);
        edges.push_back({compromised, sybil});
        sybil_votes.push_back(VoteRecord{
            .post_id = post_id,
            .author_id = sybil,
            .event_id = make_id(100000U + i),
            .timestamp = 1704067200ULL,
            .value = 1,
        });
    }

    const auto trust = redoit::protocol_core::compute_web_of_trust(root, edges);
    const double compromised_weight = trust.at(compromised);

    double sybil_weight_sum = 0.0;
    for (std::uint32_t i = 0; i < 10000U; ++i) {
        sybil_weight_sum += trust.at(make_id(10000U + i));
    }

    // Out-degree normalization ensures 10,000 Sybils cannot amplify trust above compromised node.
    EXPECT_LE(sybil_weight_sum, compromised_weight);

    const std::vector<VoteRecord> single_compromised_vote{{
        .post_id = post_id,
        .author_id = compromised,
        .event_id = make_id(500),
        .timestamp = 1704067200ULL,
        .value = 1,
    }};

    const double single_score =
        redoit::protocol_core::compute_weighted_score(post_id, single_compromised_vote, trust);
    const double sybil_score =
        redoit::protocol_core::compute_weighted_score(post_id, sybil_votes, trust);

    EXPECT_LE(sybil_score, single_score);
}

TEST(WotAndRankingTest, MedianTimestampAndVoteDeduplicationAndHotScore) {
    const std::vector<std::uint64_t> odd_relays{1000ULL, 99999999ULL, 1020ULL, 1010ULL, 1ULL};
    EXPECT_EQ(redoit::protocol_core::median_relay_timestamp(odd_relays), 1010ULL);

    const std::vector<std::uint64_t> even_relays{1000ULL, 1020ULL, 1040ULL, 99999ULL};
    EXPECT_EQ(redoit::protocol_core::median_relay_timestamp(even_relays), 1030ULL);

    EXPECT_EQ(redoit::protocol_core::median_relay_timestamp({}), 0ULL);

    const Hash32 post_id = make_id(10);
    const Hash32 alice = make_id(11);
    const Hash32 bob = make_id(12);
    const Hash32 unknown = make_id(13);

    const redoit::protocol_core::TrustMap trust{
        {alice, 1.0},
        {bob, 0.5},
    };

    const std::vector<VoteRecord> votes{
        {post_id, alice, make_id(1), 100ULL, 1},
        {post_id, alice, make_id(2), 200ULL, -1},  // latest vote flips alice to -1
        {post_id, bob, make_id(3), 150ULL, 1},
        {post_id, unknown, make_id(4), 150ULL, 1},  // untrusted -> ignored
    };

    const double s = redoit::protocol_core::compute_weighted_score(post_id, votes, trust);
    EXPECT_DOUBLE_EQ(s, -0.5);

    const RankingConfig cfg{.epoch_seconds = 1000ULL, .decay_tau_seconds = 100.0};
    const double hot_old = redoit::protocol_core::compute_hot_score(10.0, 1000ULL, cfg);
    const double hot_new = redoit::protocol_core::compute_hot_score(10.0, 1100ULL, cfg);
    const double hot_neg = redoit::protocol_core::compute_hot_score(-10.0, 1000ULL, cfg);

    EXPECT_DOUBLE_EQ(hot_old, 1.0);
    EXPECT_DOUBLE_EQ(hot_new, 2.0);
    EXPECT_DOUBLE_EQ(hot_neg, -1.0);
    EXPECT_GT(hot_new, hot_old);
    EXPECT_GT(hot_old, hot_neg);
}

}  // namespace
