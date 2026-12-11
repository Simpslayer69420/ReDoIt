#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace redoit::sync {

inline constexpr std::size_t kMaxWsFramePayload = 131072;

enum class WsOpcode : std::uint8_t {
    Continuation = 0x0,
    Text = 0x1,
    Binary = 0x2,
    Close = 0x8,
    Ping = 0x9,
    Pong = 0xA,
};

struct WsFrame {
    WsOpcode opcode = WsOpcode::Binary;
    std::vector<std::byte> payload;

    bool operator==(const WsFrame&) const = default;
};

enum class FrameParseStatus : std::uint8_t {
    Incomplete,
    Complete,
    ProtocolError,
};

/**
 * Computes RFC 6455 Sec-WebSocket-Accept value from a client's Sec-WebSocket-Key.
 */
[[nodiscard]] std::string compute_ws_accept_key(std::string_view client_key);

/**
 * Builds a client HTTP/1.1 WebSocket upgrade request and writes the generated key to out_key.
 */
[[nodiscard]] std::string build_client_handshake(
    std::string_view host_header,
    std::string_view path,
    std::string& out_key);

/**
 * Extracts Sec-WebSocket-Key from a client HTTP upgrade request (case-insensitive header).
 */
[[nodiscard]] std::optional<std::string> parse_client_upgrade_key(std::string_view http_request);

/**
 * Builds the HTTP/1.1 101 Switching Protocols response for a given client key.
 */
[[nodiscard]] std::string build_server_handshake(std::string_view client_key);

/**
 * Verifies a server's HTTP/1.1 101 Switching Protocols response against expected_client_key.
 */
[[nodiscard]] bool verify_server_handshake(
    std::string_view http_response,
    std::string_view expected_client_key);

/**
 * Encodes a single FIN WebSocket frame (masked for client->server, unmasked for server->client).
 */
[[nodiscard]] std::vector<std::byte> encode_ws_frame(
    WsOpcode opcode,
    std::span<const std::byte> payload,
    bool mask);

/**
 * Attempts to decode one WebSocket frame from buffer.
 */
[[nodiscard]] FrameParseStatus try_decode_ws_frame(
    std::span<const std::byte> buffer,
    bool require_masked,
    WsFrame& out_frame,
    std::size_t& out_consumed);

}  // namespace redoit::sync
