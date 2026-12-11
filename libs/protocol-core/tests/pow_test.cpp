#include <gtest/gtest.h>

#include <cstddef>

#include "protocol_core/hash.hpp"
#include "protocol_core/pow.hpp"
#include "protocol_core/types.hpp"

namespace {

using redoit::protocol_core::Event;
using redoit::protocol_core::EventType;
using redoit::protocol_core::Hash32;

TEST(HashAndPowTest, Sha256MatchesNistEmptyVector) {
    const Hash32 empty_hash = redoit::protocol_core::sha256({});
    EXPECT_EQ(
        redoit::protocol_core::to_hex(empty_hash),
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST(HashAndPowTest, LeadingZeroBitsAndDifficultyBoundaries) {
    Hash32 h{};
    EXPECT_EQ(redoit::protocol_core::count_leading_zero_bits(h), 256U);
    EXPECT_TRUE(redoit::protocol_core::meets_pow_difficulty(h, 256U));
    EXPECT_FALSE(redoit::protocol_core::meets_pow_difficulty(h, 257U));

    h[0] = std::byte{0x80};  // 1000_0000 -> 0 leading zeros
    EXPECT_EQ(redoit::protocol_core::count_leading_zero_bits(h), 0U);
    EXPECT_TRUE(redoit::protocol_core::meets_pow_difficulty(h, 0U));
    EXPECT_FALSE(redoit::protocol_core::meets_pow_difficulty(h, 1U));

    h[0] = std::byte{0x01};  // 0000_0001 -> 7 leading zeros
    EXPECT_EQ(redoit::protocol_core::count_leading_zero_bits(h), 7U);
    EXPECT_TRUE(redoit::protocol_core::meets_pow_difficulty(h, 7U));
    EXPECT_FALSE(redoit::protocol_core::meets_pow_difficulty(h, 8U));

    h[0] = std::byte{0x00};
    h[1] = std::byte{0x40};  // 0100_0000 -> 8 + 1 = 9 leading zeros
    EXPECT_EQ(redoit::protocol_core::count_leading_zero_bits(h), 9U);
    EXPECT_TRUE(redoit::protocol_core::meets_pow_difficulty(h, 8U));
    EXPECT_TRUE(redoit::protocol_core::meets_pow_difficulty(h, 9U));
    EXPECT_FALSE(redoit::protocol_core::meets_pow_difficulty(h, 10U));
}

TEST(HashAndPowTest, MultiThreadedMinerFindsValidPowAndMatchesEventId) {
    Event ev{};
    ev.type = EventType::Post;
    ev.author_id.fill(std::byte{0x33});
    ev.subkey_fp.fill(std::byte{0x44});
    ev.t_client = 1733900123ULL;
    ev.payload = {std::byte{0x01}, std::byte{0x02}, std::byte{0x03}};

    constexpr std::uint32_t kDifficulty = 12U;
    const auto mined = redoit::protocol_core::mine_pow(ev, kDifficulty, 4U);

    ASSERT_TRUE(mined.found);
    EXPECT_EQ(ev.nonce, mined.nonce);
    EXPECT_EQ(redoit::protocol_core::compute_event_id(ev), mined.event_id);
    EXPECT_TRUE(redoit::protocol_core::verify_event_pow(ev, kDifficulty));
    EXPECT_GE(redoit::protocol_core::count_leading_zero_bits(mined.event_id), kDifficulty);
}

}  // namespace
