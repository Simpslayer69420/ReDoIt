#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "sync/websocket.hpp"

namespace {

using namespace redoit::sync;

TEST(WebSocketTest, Rfc6455GoldenAcceptKey) {
    // RFC 6455 Section 1.3 example key
    EXPECT_EQ(
        compute_ws_accept_key("dGhlIHNhbXBsZSBub25jZQ=="),
        "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

TEST(WebSocketTest, ClientAndServerHandshakeRoundTrip) {
    std::string client_key;
    const std::string req = build_client_handshake("localhost:8080", "/", client_key);
    const auto parsed_key = parse_client_upgrade_key(req);
    ASSERT_TRUE(parsed_key.has_value());
    EXPECT_EQ(*parsed_key, client_key);

    const std::string resp = build_server_handshake(*parsed_key);
    EXPECT_TRUE(verify_server_handshake(resp, client_key));
    EXPECT_FALSE(verify_server_handshake(resp, "wrong-key"));
}

TEST(WebSocketTest, FrameEncodeDecodeSmallAndExtendedAndPartial) {
    for (const std::size_t size : {std::size_t{0}, std::size_t{5}, std::size_t{300}, std::size_t{70000}}) {
        std::vector<std::byte> payload(size);
        for (std::size_t i = 0; i < size; ++i) {
            payload[i] = static_cast<std::byte>(i & 0xFFU);
        }

        for (const bool mask : {false, true}) {
            const auto wire = encode_ws_frame(WsOpcode::Binary, payload, mask);

            // Partial buffer returns Incomplete.
            if (wire.size() > 1U) {
                WsFrame partial_frame{};
                std::size_t partial_consumed = 999U;
                EXPECT_EQ(
                    try_decode_ws_frame(
                        std::span{wire}.first(wire.size() - 1U),
                        mask,
                        partial_frame,
                        partial_consumed),
                    FrameParseStatus::Incomplete);
            }

            WsFrame decoded{};
            std::size_t consumed = 0;
            EXPECT_EQ(
                try_decode_ws_frame(wire, mask, decoded, consumed),
                FrameParseStatus::Complete);
            EXPECT_EQ(consumed, wire.size());
            EXPECT_EQ(decoded.opcode, WsOpcode::Binary);
            EXPECT_EQ(decoded.payload, payload);
        }
    }

    // Unmasked frame rejected when require_masked=true
    const std::vector<std::byte> data{std::byte{0x01}, std::byte{0x02}};
    const auto unmasked = encode_ws_frame(WsOpcode::Binary, data, false);
    WsFrame out{};
    std::size_t consumed = 0;
    EXPECT_EQ(
        try_decode_ws_frame(unmasked, true, out, consumed),
        FrameParseStatus::ProtocolError);
}

}  // namespace
