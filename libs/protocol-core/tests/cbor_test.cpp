#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol_core/cbor.hpp"
#include "protocol_core/types.hpp"

namespace {

using redoit::protocol_core::DecodeError;
using redoit::protocol_core::Event;
using redoit::protocol_core::EventType;
using redoit::protocol_core::Hash32;

Hash32 make_hash(std::uint8_t seed) {
    Hash32 h{};
    for (std::size_t i = 0; i < h.size(); ++i) {
        h[i] = static_cast<std::byte>(seed + static_cast<std::uint8_t>(i));
    }
    return h;
}

std::vector<std::byte> to_bytes(std::string_view s) {
    std::vector<std::byte> out;
    out.reserve(s.size());
    for (const char c : s) {
        out.push_back(static_cast<std::byte>(static_cast<unsigned char>(c)));
    }
    return out;
}

TEST(CborCodecTest, RoundTripsAllEventTypes) {
    for (std::uint8_t t = 1; t <= 10; ++t) {
        Event ev{};
        ev.type = static_cast<EventType>(t);
        ev.author_id = make_hash(0x10U);
        ev.subkey_fp = make_hash(0x40U);
        if ((t % 2U) == 0U) {
            ev.community_id = make_hash(0x70U);
            ev.parent_id = make_hash(0xA0U);
        }
        ev.t_client = 1733900000ULL + t;
        ev.payload = to_bytes("hello canonical cbor");
        ev.nonce = 0x123456789ABCDEF0ULL;
        ev.signature = to_bytes("sig-placeholder");

        const auto encoded = redoit::protocol_core::encode_event_signed(ev);
        const auto decoded = redoit::protocol_core::decode_event_signed(encoded);
        ASSERT_TRUE(decoded.ok()) << "Failed for EventType=" << static_cast<int>(t);
        EXPECT_EQ(decoded.value(), ev);
    }
}

TEST(CborCodecTest, GoldenDeterministicEncodingMatchesExactBytes) {
    Event ev{};
    ev.type = EventType::Post;
    ev.author_id.fill(std::byte{0x11});
    ev.subkey_fp.fill(std::byte{0x22});
    ev.community_id = std::nullopt;
    ev.parent_id = std::nullopt;
    ev.t_client = 1000ULL;
    ev.payload = {std::byte{0xCA}, std::byte{0xFE}};
    ev.nonce = 42ULL;
    ev.signature = {std::byte{0xDE}, std::byte{0xAD}, std::byte{0xBE}, std::byte{0xEF}};

    const auto encoded = redoit::protocol_core::encode_event_signed(ev);

    // Expected RFC 8949 Deterministic CBOR bytes:
    // AA (map 10)
    // 00 01 (0: 1)
    // 01 01 (1: 1)
    // 02 58 20 <32x 0x11>
    // 03 58 20 <32x 0x22>
    // 04 40 (4: bstr(0))
    // 05 40 (5: bstr(0))
    // 06 19 03 E8 (6: 1000)
    // 07 42 CA FE (7: bstr(2))
    // 08 18 2A (8: 42)
    // 09 44 DE AD BE EF (9: bstr(4))
    std::vector<std::byte> expected;
    expected.push_back(std::byte{0xAA});
    expected.push_back(std::byte{0x00});
    expected.push_back(std::byte{0x01});
    expected.push_back(std::byte{0x01});
    expected.push_back(std::byte{0x01});
    expected.push_back(std::byte{0x02});
    expected.push_back(std::byte{0x58});
    expected.push_back(std::byte{0x20});
    expected.insert(expected.end(), 32U, std::byte{0x11});
    expected.push_back(std::byte{0x03});
    expected.push_back(std::byte{0x58});
    expected.push_back(std::byte{0x20});
    expected.insert(expected.end(), 32U, std::byte{0x22});
    expected.push_back(std::byte{0x04});
    expected.push_back(std::byte{0x40});
    expected.push_back(std::byte{0x05});
    expected.push_back(std::byte{0x40});
    expected.push_back(std::byte{0x06});
    expected.push_back(std::byte{0x19});
    expected.push_back(std::byte{0x03});
    expected.push_back(std::byte{0xE8});
    expected.push_back(std::byte{0x07});
    expected.push_back(std::byte{0x42});
    expected.push_back(std::byte{0xCA});
    expected.push_back(std::byte{0xFE});
    expected.push_back(std::byte{0x08});
    expected.push_back(std::byte{0x18});
    expected.push_back(std::byte{0x2A});
    expected.push_back(std::byte{0x09});
    expected.push_back(std::byte{0x44});
    expected.push_back(std::byte{0xDE});
    expected.push_back(std::byte{0xAD});
    expected.push_back(std::byte{0xBE});
    expected.push_back(std::byte{0xEF});

    EXPECT_EQ(encoded, expected);
}

TEST(CborCodecTest, UnsignedPrefixPlusNonceMatchesUnsignedEncoding) {
    Event ev{};
    ev.type = EventType::Comment;
    ev.author_id = make_hash(0x01U);
    ev.subkey_fp = make_hash(0x02U);
    ev.t_client = 1700000000ULL;
    ev.nonce = 987654321ULL;

    auto prefix = redoit::protocol_core::encode_event_unsigned_prefix(ev);
    redoit::protocol_core::append_cbor_uint(prefix, ev.nonce);

    EXPECT_EQ(prefix, redoit::protocol_core::encode_event_unsigned(ev));
}

TEST(CborCodecTest, RejectsEmptyAndOversizedAndTrailingBytes) {
    const auto empty_res = redoit::protocol_core::decode_event_signed({});
    ASSERT_FALSE(empty_res.ok());
    EXPECT_EQ(empty_res.error(), DecodeError::EmptyInput);

    std::vector<std::byte> too_large(redoit::protocol_core::kMaxEventWireBytes + 1U, std::byte{0});
    const auto large_res = redoit::protocol_core::decode_event_signed(too_large);
    ASSERT_FALSE(large_res.ok());
    EXPECT_EQ(large_res.error(), DecodeError::TooLarge);

    Event ev{};
    auto valid = redoit::protocol_core::encode_event_signed(ev);
    valid.push_back(std::byte{0x00});
    const auto trailing_res = redoit::protocol_core::decode_event_signed(valid);
    ASSERT_FALSE(trailing_res.ok());
    EXPECT_EQ(trailing_res.error(), DecodeError::TrailingBytes);
}

TEST(CborCodecTest, RejectsNonCanonicalIntegerEncoding) {
    Event ev{};
    auto bytes = redoit::protocol_core::encode_event_signed(ev);
    // Replace key 0's value (0x01) at index 2 with non-canonical 1-byte uint (0x18 0x01).
    ASSERT_EQ(bytes[1], std::byte{0x00});
    ASSERT_EQ(bytes[2], std::byte{0x01});
    bytes[2] = std::byte{0x18};
    bytes.insert(bytes.begin() + 3, std::byte{0x01});

    const auto res = redoit::protocol_core::decode_event_signed(bytes);
    ASSERT_FALSE(res.ok());
    EXPECT_EQ(res.error(), DecodeError::NonCanonicalInteger);
}

TEST(CborCodecTest, RejectsInvalidVersionTypeKeyOrderAndHashLength) {
    Event ev{};

    // Wrong version
    auto bad_ver = redoit::protocol_core::encode_event_signed(ev);
    bad_ver[2] = std::byte{0x02};
    auto res = redoit::protocol_core::decode_event_signed(bad_ver);
    ASSERT_FALSE(res.ok());
    EXPECT_EQ(res.error(), DecodeError::InvalidProtocolVersion);

    // Invalid EventType (0 or 11)
    auto bad_type = redoit::protocol_core::encode_event_signed(ev);
    bad_type[4] = std::byte{0x0B};
    res = redoit::protocol_core::decode_event_signed(bad_type);
    ASSERT_FALSE(res.ok());
    EXPECT_EQ(res.error(), DecodeError::InvalidEventType);

    // Wrong key order (key 0 swapped to key 1)
    auto bad_order = redoit::protocol_core::encode_event_signed(ev);
    bad_order[1] = std::byte{0x01};
    res = redoit::protocol_core::decode_event_signed(bad_order);
    ASSERT_FALSE(res.ok());
    EXPECT_EQ(res.error(), DecodeError::InvalidKeyOrder);

    // Wrong community_id hash length (1 byte instead of 0 or 32)
    ev.community_id = std::nullopt;
    auto bad_hash = redoit::protocol_core::encode_event_signed(ev);
    // Locate key 4 followed by 0x40 (empty bstr) and turn into 1-byte bstr 0x41 0xAA
    bool mutated = false;
    for (std::size_t i = 0; i + 1U < bad_hash.size(); ++i) {
        if (bad_hash[i] == std::byte{0x04} && bad_hash[i + 1U] == std::byte{0x40}) {
            bad_hash[i + 1U] = std::byte{0x41};
            bad_hash.insert(bad_hash.begin() + static_cast<std::ptrdiff_t>(i + 2U), std::byte{0xAA});
            mutated = true;
            break;
        }
    }
    ASSERT_TRUE(mutated);
    res = redoit::protocol_core::decode_event_signed(bad_hash);
    ASSERT_FALSE(res.ok());
    EXPECT_EQ(res.error(), DecodeError::InvalidHashLength);
}

}  // namespace
