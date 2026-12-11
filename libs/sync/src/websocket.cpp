#include "sync/websocket.hpp"

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <stdexcept>

namespace redoit::sync {

namespace {

constexpr std::string_view kWsMagicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

[[nodiscard]] std::string to_lower_ascii(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (const char ch : input) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

[[nodiscard]] std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() &&
           (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() &&
           (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1U);
    }
    return sv;
}

[[nodiscard]] std::string base64_encode(std::span<const std::byte> data) {
    const std::size_t out_len = 4U * ((data.size() + 2U) / 3U);
    std::string out(out_len + 1U, '\0');
    const int written = EVP_EncodeBlock(
        reinterpret_cast<unsigned char*>(out.data()),
        reinterpret_cast<const unsigned char*>(data.data()),
        static_cast<int>(data.size()));
    if (written < 0) {
        throw std::runtime_error("EVP_EncodeBlock failed");
    }
    out.resize(static_cast<std::size_t>(written));
    return out;
}

[[nodiscard]] std::optional<std::string> find_header_value(
    std::string_view http_headers,
    std::string_view lower_header_name) {
    std::size_t pos = 0;
    while (pos < http_headers.size()) {
        const std::size_t line_end = http_headers.find('\n', pos);
        const std::size_t line_len =
            (line_end == std::string_view::npos) ? (http_headers.size() - pos) : (line_end - pos);
        const std::size_t next_pos =
            (line_end == std::string_view::npos) ? http_headers.size() : line_end + 1U;
        const std::string_view line = trim_ascii(http_headers.substr(pos, line_len));
        pos = next_pos;

        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) {
            continue;
        }
        const std::string name = to_lower_ascii(trim_ascii(line.substr(0, colon)));
        if (name == lower_header_name) {
            return std::string(trim_ascii(line.substr(colon + 1U)));
        }
    }
    return std::nullopt;
}

}  // namespace

std::string compute_ws_accept_key(std::string_view client_key) {
    std::string combined;
    combined.reserve(client_key.size() + kWsMagicGuid.size());
    combined.append(client_key);
    combined.append(kWsMagicGuid);

    std::array<std::byte, 20> sha1_digest{};
    unsigned int digest_len = 0;
    if (EVP_Digest(
            combined.data(),
            combined.size(),
            reinterpret_cast<unsigned char*>(sha1_digest.data()),
            &digest_len,
            EVP_sha1(),
            nullptr) != 1 ||
        digest_len != sha1_digest.size()) {
        throw std::runtime_error("EVP_Digest(SHA-1) failed");
    }

    return base64_encode(sha1_digest);
}

std::string build_client_handshake(
    std::string_view host_header,
    std::string_view path,
    std::string& out_key) {
    std::array<std::byte, 16> nonce{};
    if (RAND_bytes(reinterpret_cast<unsigned char*>(nonce.data()), static_cast<int>(nonce.size())) !=
        1) {
        throw std::runtime_error("RAND_bytes failed");
    }
    out_key = base64_encode(nonce);

    std::string req;
    req.reserve(256U);
    req.append("GET ");
    req.append(path.empty() ? std::string_view{"/"} : path);
    req.append(" HTTP/1.1\r\nHost: ");
    req.append(host_header);
    req.append("\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ");
    req.append(out_key);
    req.append("\r\nSec-WebSocket-Version: 13\r\n\r\n");
    return req;
}

std::optional<std::string> parse_client_upgrade_key(std::string_view http_request) {
    if (!http_request.starts_with("GET ")) {
        return std::nullopt;
    }
    const auto upgrade = find_header_value(http_request, "upgrade");
    if (!upgrade.has_value() || to_lower_ascii(*upgrade) != "websocket") {
        return std::nullopt;
    }
    const auto key = find_header_value(http_request, "sec-websocket-key");
    if (!key.has_value() || key->empty()) {
        return std::nullopt;
    }
    return key;
}

std::string build_server_handshake(std::string_view client_key) {
    const std::string accept = compute_ws_accept_key(client_key);
    std::string resp;
    resp.reserve(160U);
    resp.append(
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: ");
    resp.append(accept);
    resp.append("\r\n\r\n");
    return resp;
}

bool verify_server_handshake(
    std::string_view http_response,
    std::string_view expected_client_key) {
    if (!http_response.starts_with("HTTP/1.1 101")) {
        return false;
    }
    const auto accept = find_header_value(http_response, "sec-websocket-accept");
    if (!accept.has_value()) {
        return false;
    }
    return *accept == compute_ws_accept_key(expected_client_key);
}

std::vector<std::byte> encode_ws_frame(
    WsOpcode opcode,
    std::span<const std::byte> payload,
    bool mask) {
    if (payload.size() > kMaxWsFramePayload) {
        throw std::length_error("WebSocket payload exceeds kMaxWsFramePayload");
    }

    std::vector<std::byte> out;
    out.reserve(14U + payload.size());

    const auto b0 = static_cast<std::uint8_t>(0x80U | static_cast<std::uint8_t>(opcode));
    out.push_back(static_cast<std::byte>(b0));

    const std::uint8_t mask_bit = mask ? 0x80U : 0x00U;
    if (payload.size() < 126U) {
        out.push_back(static_cast<std::byte>(mask_bit | static_cast<std::uint8_t>(payload.size())));
    } else if (payload.size() <= 65535U) {
        out.push_back(static_cast<std::byte>(mask_bit | 126U));
        out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(payload.size() >> 8U)));
        out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(payload.size() & 0xFFU)));
    } else {
        out.push_back(static_cast<std::byte>(mask_bit | 127U));
        const auto len64 = static_cast<std::uint64_t>(payload.size());
        for (int shift = 56; shift >= 0; shift -= 8) {
            out.push_back(static_cast<std::byte>(
                static_cast<std::uint8_t>((len64 >> static_cast<unsigned>(shift)) & 0xFFULL)));
        }
    }

    if (!mask) {
        out.insert(out.end(), payload.begin(), payload.end());
        return out;
    }

    std::array<std::byte, 4> mask_key{};
    if (RAND_bytes(
            reinterpret_cast<unsigned char*>(mask_key.data()),
            static_cast<int>(mask_key.size())) != 1) {
        throw std::runtime_error("RAND_bytes failed");
    }
    out.insert(out.end(), mask_key.begin(), mask_key.end());

    const std::size_t base = out.size();
    out.resize(base + payload.size());
    for (std::size_t i = 0; i < payload.size(); ++i) {
        out[base + i] = payload[i] ^ mask_key[i % 4U];
    }
    return out;
}

FrameParseStatus try_decode_ws_frame(
    std::span<const std::byte> buffer,
    bool require_masked,
    WsFrame& out_frame,
    std::size_t& out_consumed) {
    out_consumed = 0;
    if (buffer.size() < 2U) {
        return FrameParseStatus::Incomplete;
    }

    const auto b0 = std::to_integer<std::uint8_t>(buffer[0]);
    const auto b1 = std::to_integer<std::uint8_t>(buffer[1]);

    const bool fin = (b0 & 0x80U) != 0U;
    const auto rsv = static_cast<std::uint8_t>(b0 & 0x70U);
    const auto raw_opcode = static_cast<std::uint8_t>(b0 & 0x0FU);
    if (!fin || rsv != 0U) {
        return FrameParseStatus::ProtocolError;
    }

    switch (raw_opcode) {
        case static_cast<std::uint8_t>(WsOpcode::Continuation):
        case static_cast<std::uint8_t>(WsOpcode::Text):
        case static_cast<std::uint8_t>(WsOpcode::Binary):
        case static_cast<std::uint8_t>(WsOpcode::Close):
        case static_cast<std::uint8_t>(WsOpcode::Ping):
        case static_cast<std::uint8_t>(WsOpcode::Pong):
            break;
        default:
            return FrameParseStatus::ProtocolError;
    }

    const bool masked = (b1 & 0x80U) != 0U;
    if (require_masked && !masked) {
        return FrameParseStatus::ProtocolError;
    }

    std::size_t offset = 2U;
    std::uint64_t payload_len = static_cast<std::uint64_t>(b1 & 0x7FU);
    if (payload_len == 126ULL) {
        if (buffer.size() < offset + 2U) {
            return FrameParseStatus::Incomplete;
        }
        payload_len = (static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(buffer[offset])) << 8U) |
                      static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(buffer[offset + 1U]));
        offset += 2U;
    } else if (payload_len == 127ULL) {
        if (buffer.size() < offset + 8U) {
            return FrameParseStatus::Incomplete;
        }
        payload_len = 0;
        for (std::size_t i = 0; i < 8U; ++i) {
            payload_len = (payload_len << 8U) |
                          static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(buffer[offset + i]));
        }
        if ((payload_len >> 63U) != 0ULL) {
            return FrameParseStatus::ProtocolError;
        }
        offset += 8U;
    }

    if (payload_len > kMaxWsFramePayload) {
        return FrameParseStatus::ProtocolError;
    }

    const std::size_t mask_len = masked ? 4U : 0U;
    const std::size_t total_len = offset + mask_len + static_cast<std::size_t>(payload_len);
    if (buffer.size() < total_len) {
        return FrameParseStatus::Incomplete;
    }

    out_frame.opcode = static_cast<WsOpcode>(raw_opcode);
    out_frame.payload.resize(static_cast<std::size_t>(payload_len));

    const auto payload_span =
        buffer.subspan(offset + mask_len, static_cast<std::size_t>(payload_len));
    if (!masked) {
        std::copy(payload_span.begin(), payload_span.end(), out_frame.payload.begin());
    } else {
        const auto mask_span = buffer.subspan(offset, 4U);
        for (std::size_t i = 0; i < payload_span.size(); ++i) {
            out_frame.payload[i] = payload_span[i] ^ mask_span[i % 4U];
        }
    }

    out_consumed = total_len;
    return FrameParseStatus::Complete;
}

}  // namespace redoit::sync
