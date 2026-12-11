#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

#include "protocol_core/event.hpp"

namespace redoit::protocol_core {

enum class DecodeError : std::uint8_t {
    EmptyInput,
    TooLarge,
    Truncated,
    NonCanonicalInteger,
    UnsupportedMajorType,
    InvalidMapHeader,
    InvalidKeyOrder,
    InvalidProtocolVersion,
    InvalidEventType,
    InvalidHashLength,
    PayloadTooLarge,
    TrailingBytes,
};

struct DecodeResult {
    std::variant<Event, DecodeError> data;

    [[nodiscard]] bool ok() const noexcept {
        return std::holds_alternative<Event>(data);
    }

    [[nodiscard]] const Event& value() const {
        return std::get<Event>(data);
    }

    [[nodiscard]] Event& value() {
        return std::get<Event>(data);
    }

    [[nodiscard]] DecodeError error() const {
        return std::get<DecodeError>(data);
    }
};

/**
 * Appends a strict RFC 8949 shortest-form CBOR unsigned integer (major type 0).
 */
void append_cbor_uint(std::vector<std::byte>& out, std::uint64_t value);

/**
 * Encodes keys 0..7 plus key 8 tag (0x08) under a 9-entry map header (0xA9),
 * ready for appending the canonical CBOR uint(nonce) during PoW mining.
 */
[[nodiscard]] std::vector<std::byte> encode_event_unsigned_prefix(const Event& event);

/**
 * Encodes the unsigned event (keys 0..8) in Deterministic CBOR for ID hashing and signing.
 */
[[nodiscard]] std::vector<std::byte> encode_event_unsigned(const Event& event);

/**
 * Encodes the full signed event (keys 0..9) in Deterministic CBOR wire format.
 */
[[nodiscard]] std::vector<std::byte> encode_event_signed(const Event& event);

/**
 * Strictly decodes a Deterministic CBOR signed event from untrusted wire bytes.
 */
[[nodiscard]] DecodeResult decode_event_signed(std::span<const std::byte> wire_bytes);

}  // namespace redoit::protocol_core
