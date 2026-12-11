#include "protocol_core/cbor.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <variant>

#include "cbor_detail.hpp"

namespace redoit::protocol_core {

namespace {

using detail::kAiEightBytes;
using detail::kAiFourBytes;
using detail::kAiOneByte;
using detail::kAiTwoBytes;
using detail::kMajorBstr;
using detail::kMajorMap;
using detail::kMajorUint;

void append_optional_hash(std::vector<std::byte>& out, const std::optional<Hash32>& hash) {
    if (hash.has_value()) {
        detail::append_bstr(out, *hash);
    } else {
        detail::append_head(out, kMajorBstr, 0ULL);
    }
}

void append_keys_0_through_7(std::vector<std::byte>& out, const Event& event) {
    // Key 0: version
    append_cbor_uint(out, 0ULL);
    append_cbor_uint(out, event.version);

    // Key 1: type
    append_cbor_uint(out, 1ULL);
    append_cbor_uint(out, static_cast<std::uint64_t>(event.type));

    // Key 2: author_id (32 bytes)
    append_cbor_uint(out, 2ULL);
    detail::append_bstr(out, event.author_id);

    // Key 3: subkey_fp (32 bytes)
    append_cbor_uint(out, 3ULL);
    detail::append_bstr(out, event.subkey_fp);

    // Key 4: community_id (0 or 32 bytes)
    append_cbor_uint(out, 4ULL);
    append_optional_hash(out, event.community_id);

    // Key 5: parent_id (0 or 32 bytes)
    append_cbor_uint(out, 5ULL);
    append_optional_hash(out, event.parent_id);

    // Key 6: t_client
    append_cbor_uint(out, 6ULL);
    append_cbor_uint(out, event.t_client);

    // Key 7: payload
    append_cbor_uint(out, 7ULL);
    detail::append_bstr(out, event.payload);
}

class SpanReader {
public:
    explicit SpanReader(std::span<const std::byte> input) noexcept : buf_(input) {}

    [[nodiscard]] std::size_t remaining() const noexcept {
        return buf_.size() - pos_;
    }

    [[nodiscard]] bool read_byte(std::uint8_t& out) noexcept {
        if (pos_ >= buf_.size()) {
            return false;
        }
        out = std::to_integer<std::uint8_t>(buf_[pos_]);
        ++pos_;
        return true;
    }

    [[nodiscard]] bool read_span(std::size_t count, std::span<const std::byte>& out) noexcept {
        if (count > remaining()) {
            return false;
        }
        out = buf_.subspan(pos_, count);
        pos_ += count;
        return true;
    }

    [[nodiscard]] std::variant<std::uint64_t, DecodeError> read_head(
        std::uint8_t expected_major,
        DecodeError major_mismatch_error) noexcept {
        std::uint8_t initial = 0;
        if (!read_byte(initial)) {
            return DecodeError::Truncated;
        }

        const auto major = static_cast<std::uint8_t>(initial >> 5U);
        const auto ai = static_cast<std::uint8_t>(initial & 0x1FU);

        if (major != expected_major) {
            return major_mismatch_error;
        }

        if (ai < kAiOneByte) {
            return static_cast<std::uint64_t>(ai);
        }

        std::size_t extra_bytes = 0;
        std::uint64_t min_canonical = 0;
        if (ai == kAiOneByte) {
            extra_bytes = 1U;
            min_canonical = 24ULL;
        } else if (ai == kAiTwoBytes) {
            extra_bytes = 2U;
            min_canonical = static_cast<std::uint64_t>(std::numeric_limits<std::uint8_t>::max()) + 1ULL;
        } else if (ai == kAiFourBytes) {
            extra_bytes = 4U;
            min_canonical = static_cast<std::uint64_t>(std::numeric_limits<std::uint16_t>::max()) + 1ULL;
        } else if (ai == kAiEightBytes) {
            extra_bytes = 8U;
            min_canonical = static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) + 1ULL;
        } else {
            // AI 28..31 (reserved / indefinite-length) are rejected under Deterministic CBOR.
            return DecodeError::NonCanonicalInteger;
        }

        std::span<const std::byte> arg_bytes;
        if (!read_span(extra_bytes, arg_bytes)) {
            return DecodeError::Truncated;
        }

        std::uint64_t value = 0;
        for (const std::byte b : arg_bytes) {
            value = (value << 8U) | static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(b));
        }

        // Enforce RFC 8949 Section 4.2.1 shortest-form integer encoding.
        if (value < min_canonical) {
            return DecodeError::NonCanonicalInteger;
        }

        return value;
    }

    [[nodiscard]] std::variant<std::span<const std::byte>, DecodeError> read_bstr() noexcept {
        const auto len_res = read_head(kMajorBstr, DecodeError::UnsupportedMajorType);
        if (std::holds_alternative<DecodeError>(len_res)) {
            return std::get<DecodeError>(len_res);
        }
        const std::uint64_t len = std::get<std::uint64_t>(len_res);
        if (len > remaining()) {
            return DecodeError::Truncated;
        }
        std::span<const std::byte> out;
        if (!read_span(static_cast<std::size_t>(len), out)) {
            return DecodeError::Truncated;
        }
        return out;
    }

private:
    std::span<const std::byte> buf_;
    std::size_t pos_ = 0;
};

[[nodiscard]] Hash32 copy_hash32(std::span<const std::byte> src) noexcept {
    Hash32 out{};
    std::copy_n(src.begin(), out.size(), out.begin());
    return out;
}

}  // namespace

void append_cbor_uint(std::vector<std::byte>& out, std::uint64_t value) {
    detail::append_uint(out, value);
}

std::vector<std::byte> encode_event_unsigned_prefix(const Event& event) {
    std::vector<std::byte> out;
    out.reserve(160U + event.payload.size());
    detail::append_head(out, kMajorMap, 9ULL);
    append_keys_0_through_7(out, event);
    append_cbor_uint(out, 8ULL);
    return out;
}

std::vector<std::byte> encode_event_unsigned(const Event& event) {
    std::vector<std::byte> out = encode_event_unsigned_prefix(event);
    append_cbor_uint(out, event.nonce);
    return out;
}

std::vector<std::byte> encode_event_signed(const Event& event) {
    std::vector<std::byte> out;
    out.reserve(192U + event.payload.size() + event.signature.size());
    detail::append_head(out, kMajorMap, 10ULL);
    append_keys_0_through_7(out, event);

    // Key 8: nonce
    append_cbor_uint(out, 8ULL);
    append_cbor_uint(out, event.nonce);

    // Key 9: signature
    append_cbor_uint(out, 9ULL);
    detail::append_bstr(out, event.signature);

    return out;
}

DecodeResult decode_event_signed(std::span<const std::byte> wire_bytes) {
    if (wire_bytes.empty()) {
        return DecodeResult{DecodeError::EmptyInput};
    }
    if (wire_bytes.size() > kMaxEventWireBytes) {
        return DecodeResult{DecodeError::TooLarge};
    }

    SpanReader reader(wire_bytes);

    const auto map_len_res = reader.read_head(kMajorMap, DecodeError::InvalidMapHeader);
    if (std::holds_alternative<DecodeError>(map_len_res)) {
        return DecodeResult{std::get<DecodeError>(map_len_res)};
    }
    if (std::get<std::uint64_t>(map_len_res) != 10ULL) {
        return DecodeResult{DecodeError::InvalidMapHeader};
    }

    Event event{};
    for (std::uint64_t expected_key = 0; expected_key < 10ULL; ++expected_key) {
        const auto key_res = reader.read_head(kMajorUint, DecodeError::UnsupportedMajorType);
        if (std::holds_alternative<DecodeError>(key_res)) {
            return DecodeResult{std::get<DecodeError>(key_res)};
        }
        if (std::get<std::uint64_t>(key_res) != expected_key) {
            return DecodeResult{DecodeError::InvalidKeyOrder};
        }

        switch (expected_key) {
            case 0: {
                const auto ver_res = reader.read_head(kMajorUint, DecodeError::UnsupportedMajorType);
                if (std::holds_alternative<DecodeError>(ver_res)) {
                    return DecodeResult{std::get<DecodeError>(ver_res)};
                }
                const std::uint64_t ver = std::get<std::uint64_t>(ver_res);
                if (ver != kProtocolVersion) {
                    return DecodeResult{DecodeError::InvalidProtocolVersion};
                }
                event.version = static_cast<std::uint32_t>(ver);
                break;
            }
            case 1: {
                const auto type_res = reader.read_head(kMajorUint, DecodeError::UnsupportedMajorType);
                if (std::holds_alternative<DecodeError>(type_res)) {
                    return DecodeResult{std::get<DecodeError>(type_res)};
                }
                const std::uint64_t raw_type = std::get<std::uint64_t>(type_res);
                if (!is_valid_event_type(raw_type)) {
                    return DecodeResult{DecodeError::InvalidEventType};
                }
                event.type = static_cast<EventType>(raw_type);
                break;
            }
            case 2: {
                const auto bstr_res = reader.read_bstr();
                if (std::holds_alternative<DecodeError>(bstr_res)) {
                    return DecodeResult{std::get<DecodeError>(bstr_res)};
                }
                const auto bytes = std::get<std::span<const std::byte>>(bstr_res);
                if (bytes.size() != 32U) {
                    return DecodeResult{DecodeError::InvalidHashLength};
                }
                event.author_id = copy_hash32(bytes);
                break;
            }
            case 3: {
                const auto bstr_res = reader.read_bstr();
                if (std::holds_alternative<DecodeError>(bstr_res)) {
                    return DecodeResult{std::get<DecodeError>(bstr_res)};
                }
                const auto bytes = std::get<std::span<const std::byte>>(bstr_res);
                if (bytes.size() != 32U) {
                    return DecodeResult{DecodeError::InvalidHashLength};
                }
                event.subkey_fp = copy_hash32(bytes);
                break;
            }
            case 4: {
                const auto bstr_res = reader.read_bstr();
                if (std::holds_alternative<DecodeError>(bstr_res)) {
                    return DecodeResult{std::get<DecodeError>(bstr_res)};
                }
                const auto bytes = std::get<std::span<const std::byte>>(bstr_res);
                if (bytes.empty()) {
                    event.community_id = std::nullopt;
                } else if (bytes.size() == 32U) {
                    event.community_id = copy_hash32(bytes);
                } else {
                    return DecodeResult{DecodeError::InvalidHashLength};
                }
                break;
            }
            case 5: {
                const auto bstr_res = reader.read_bstr();
                if (std::holds_alternative<DecodeError>(bstr_res)) {
                    return DecodeResult{std::get<DecodeError>(bstr_res)};
                }
                const auto bytes = std::get<std::span<const std::byte>>(bstr_res);
                if (bytes.empty()) {
                    event.parent_id = std::nullopt;
                } else if (bytes.size() == 32U) {
                    event.parent_id = copy_hash32(bytes);
                } else {
                    return DecodeResult{DecodeError::InvalidHashLength};
                }
                break;
            }
            case 6: {
                const auto ts_res = reader.read_head(kMajorUint, DecodeError::UnsupportedMajorType);
                if (std::holds_alternative<DecodeError>(ts_res)) {
                    return DecodeResult{std::get<DecodeError>(ts_res)};
                }
                event.t_client = std::get<std::uint64_t>(ts_res);
                break;
            }
            case 7: {
                const auto bstr_res = reader.read_bstr();
                if (std::holds_alternative<DecodeError>(bstr_res)) {
                    return DecodeResult{std::get<DecodeError>(bstr_res)};
                }
                const auto bytes = std::get<std::span<const std::byte>>(bstr_res);
                if (bytes.size() > kMaxPayloadBytes) {
                    return DecodeResult{DecodeError::PayloadTooLarge};
                }
                event.payload.assign(bytes.begin(), bytes.end());
                break;
            }
            case 8: {
                const auto nonce_res = reader.read_head(kMajorUint, DecodeError::UnsupportedMajorType);
                if (std::holds_alternative<DecodeError>(nonce_res)) {
                    return DecodeResult{std::get<DecodeError>(nonce_res)};
                }
                event.nonce = std::get<std::uint64_t>(nonce_res);
                break;
            }
            case 9: {
                const auto bstr_res = reader.read_bstr();
                if (std::holds_alternative<DecodeError>(bstr_res)) {
                    return DecodeResult{std::get<DecodeError>(bstr_res)};
                }
                const auto bytes = std::get<std::span<const std::byte>>(bstr_res);
                event.signature.assign(bytes.begin(), bytes.end());
                break;
            }
            default:
                return DecodeResult{DecodeError::InvalidKeyOrder};
        }
    }

    if (reader.remaining() != 0U) {
        return DecodeResult{DecodeError::TrailingBytes};
    }

    return DecodeResult{std::move(event)};
}

}  // namespace redoit::protocol_core
