#include "protocol_core/wire.hpp"

#include <algorithm>
#include <type_traits>

#include "cbor_detail.hpp"
#include "protocol_core/cbor.hpp"

namespace redoit::protocol_core {

namespace {

inline constexpr std::size_t kMaxWireFrameBytes = 131072;

void append_filter_map(std::vector<std::byte>& out, const SubscriptionFilter& f) {
    std::uint64_t entries = 0;
    if (f.community_id.has_value()) {
        ++entries;
    }
    if (f.parent_id.has_value()) {
        ++entries;
    }
    if (f.author_id.has_value()) {
        ++entries;
    }
    if (f.since.has_value()) {
        ++entries;
    }
    if (f.limit.has_value()) {
        ++entries;
    }
    if (f.type.has_value()) {
        ++entries;
    }

    detail::append_head(out, detail::kMajorMap, entries);
    if (f.community_id.has_value()) {
        detail::append_uint(out, 0ULL);
        detail::append_bstr(out, *f.community_id);
    }
    if (f.parent_id.has_value()) {
        detail::append_uint(out, 1ULL);
        detail::append_bstr(out, *f.parent_id);
    }
    if (f.author_id.has_value()) {
        detail::append_uint(out, 2ULL);
        detail::append_bstr(out, *f.author_id);
    }
    if (f.since.has_value()) {
        detail::append_uint(out, 3ULL);
        detail::append_uint(out, *f.since);
    }
    if (f.limit.has_value()) {
        detail::append_uint(out, 4ULL);
        detail::append_uint(out, *f.limit);
    }
    if (f.type.has_value()) {
        detail::append_uint(out, 5ULL);
        detail::append_uint(out, static_cast<std::uint64_t>(*f.type));
    }
}

[[nodiscard]] bool read_hash32_bstr(detail::StrictCborReader& reader, Hash32& out) noexcept {
    std::span<const std::byte> span;
    if (!reader.read_bstr(span) || span.size() != 32U) {
        return false;
    }
    std::copy_n(span.begin(), out.size(), out.begin());
    return true;
}

[[nodiscard]] bool read_filter_map(
    detail::StrictCborReader& reader,
    SubscriptionFilter& out) noexcept {
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len > 6ULL) {
        return false;
    }

    std::uint64_t min_key = 0;
    for (std::uint64_t i = 0; i < map_len; ++i) {
        std::uint64_t key = 0;
        if (!reader.read_uint(key) || key < min_key || key > 5ULL) {
            return false;
        }
        min_key = key + 1ULL;

        switch (key) {
            case 0: {
                Hash32 h{};
                if (!read_hash32_bstr(reader, h)) {
                    return false;
                }
                out.community_id = h;
                break;
            }
            case 1: {
                Hash32 h{};
                if (!read_hash32_bstr(reader, h)) {
                    return false;
                }
                out.parent_id = h;
                break;
            }
            case 2: {
                Hash32 h{};
                if (!read_hash32_bstr(reader, h)) {
                    return false;
                }
                out.author_id = h;
                break;
            }
            case 3: {
                std::uint64_t v = 0;
                if (!reader.read_uint(v)) {
                    return false;
                }
                out.since = v;
                break;
            }
            case 4: {
                std::uint64_t v = 0;
                if (!reader.read_uint(v)) {
                    return false;
                }
                out.limit = v;
                break;
            }
            case 5: {
                std::uint64_t raw = 0;
                if (!reader.read_uint(raw) || !is_valid_event_type(raw)) {
                    return false;
                }
                out.type = static_cast<EventType>(raw);
                break;
            }
            default:
                return false;
        }
    }
    return true;
}

[[nodiscard]] bool extract_canonical_event_bytes(
    detail::StrictCborReader& reader,
    std::vector<std::byte>& out) {
    const std::size_t start = reader.position();
    const auto remaining_bytes = reader.slice(start, start + reader.remaining());
    const auto decoded = decode_event_signed(remaining_bytes);
    if (!decoded.ok()) {
        return false;
    }
    const auto reencoded = encode_event_signed(decoded.value());
    if (reencoded.size() != remaining_bytes.size() ||
        !std::equal(reencoded.begin(), reencoded.end(), remaining_bytes.begin())) {
        return false;
    }
    out.assign(remaining_bytes.begin(), remaining_bytes.end());
    return true;
}

}  // namespace

std::vector<std::byte> encode_wire_message(const WireMessage& msg) {
    std::vector<std::byte> out;
    std::visit(
        [&out](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, PublishMessage>) {
                detail::append_head(out, detail::kMajorArray, 2ULL);
                detail::append_uint(out, static_cast<std::uint64_t>(WireMessageType::Publish));
                out.insert(out.end(), m.raw_event_cbor.begin(), m.raw_event_cbor.end());
            } else if constexpr (std::is_same_v<T, SubscribeMessage>) {
                detail::append_head(out, detail::kMajorArray, 3ULL);
                detail::append_uint(out, static_cast<std::uint64_t>(WireMessageType::Subscribe));
                detail::append_tstr(out, m.sub_id);
                append_filter_map(out, m.filter);
            } else if constexpr (std::is_same_v<T, UnsubscribeMessage>) {
                detail::append_head(out, detail::kMajorArray, 2ULL);
                detail::append_uint(out, static_cast<std::uint64_t>(WireMessageType::Unsubscribe));
                detail::append_tstr(out, m.sub_id);
            } else if constexpr (std::is_same_v<T, AckMessage>) {
                detail::append_head(out, detail::kMajorArray, 4ULL);
                detail::append_uint(out, static_cast<std::uint64_t>(WireMessageType::Ack));
                detail::append_bstr(out, m.event_id);
                detail::append_bool(out, m.accepted);
                detail::append_tstr(out, m.reason);
            } else if constexpr (std::is_same_v<T, EventMessage>) {
                detail::append_head(out, detail::kMajorArray, 4ULL);
                detail::append_uint(out, static_cast<std::uint64_t>(WireMessageType::EventMsg));
                detail::append_tstr(out, m.sub_id);
                detail::append_uint(out, m.t_relay);
                out.insert(out.end(), m.raw_event_cbor.begin(), m.raw_event_cbor.end());
            } else if constexpr (std::is_same_v<T, EoseMessage>) {
                detail::append_head(out, detail::kMajorArray, 2ULL);
                detail::append_uint(out, static_cast<std::uint64_t>(WireMessageType::Eose));
                detail::append_tstr(out, m.sub_id);
            } else if constexpr (std::is_same_v<T, PolicyMessage>) {
                detail::append_head(out, detail::kMajorArray, 2ULL);
                detail::append_uint(out, static_cast<std::uint64_t>(WireMessageType::Policy));
                detail::append_head(out, detail::kMajorMap, m.min_pow.size());
                for (const auto& [type, diff] : m.min_pow) {
                    detail::append_uint(out, static_cast<std::uint64_t>(type));
                    detail::append_uint(out, diff);
                }
            }
        },
        msg);
    return out;
}

std::optional<WireMessage> decode_wire_message(std::span<const std::byte> frame_bytes) {
    if (frame_bytes.empty() || frame_bytes.size() > kMaxWireFrameBytes) {
        return std::nullopt;
    }

    detail::StrictCborReader reader(frame_bytes);
    std::uint64_t arr_len = 0;
    std::uint64_t msg_type = 0;
    if (!reader.read_head(detail::kMajorArray, arr_len) || arr_len < 2ULL ||
        !reader.read_uint(msg_type)) {
        return std::nullopt;
    }

    switch (msg_type) {
        case static_cast<std::uint64_t>(WireMessageType::Publish): {
            if (arr_len != 2ULL) {
                return std::nullopt;
            }
            PublishMessage m{};
            if (!extract_canonical_event_bytes(reader, m.raw_event_cbor)) {
                return std::nullopt;
            }
            return m;
        }
        case static_cast<std::uint64_t>(WireMessageType::Subscribe): {
            if (arr_len != 3ULL) {
                return std::nullopt;
            }
            SubscribeMessage m{};
            if (!reader.read_tstr(m.sub_id) || !read_filter_map(reader, m.filter) ||
                reader.remaining() != 0U) {
                return std::nullopt;
            }
            return m;
        }
        case static_cast<std::uint64_t>(WireMessageType::Unsubscribe): {
            if (arr_len != 2ULL) {
                return std::nullopt;
            }
            UnsubscribeMessage m{};
            if (!reader.read_tstr(m.sub_id) || reader.remaining() != 0U) {
                return std::nullopt;
            }
            return m;
        }
        case static_cast<std::uint64_t>(WireMessageType::Ack): {
            if (arr_len != 4ULL) {
                return std::nullopt;
            }
            AckMessage m{};
            if (!read_hash32_bstr(reader, m.event_id) || !reader.read_bool(m.accepted) ||
                !reader.read_tstr(m.reason) || reader.remaining() != 0U) {
                return std::nullopt;
            }
            return m;
        }
        case static_cast<std::uint64_t>(WireMessageType::EventMsg): {
            if (arr_len != 4ULL) {
                return std::nullopt;
            }
            EventMessage m{};
            if (!reader.read_tstr(m.sub_id) || !reader.read_uint(m.t_relay) ||
                !extract_canonical_event_bytes(reader, m.raw_event_cbor)) {
                return std::nullopt;
            }
            return m;
        }
        case static_cast<std::uint64_t>(WireMessageType::Eose): {
            if (arr_len != 2ULL) {
                return std::nullopt;
            }
            EoseMessage m{};
            if (!reader.read_tstr(m.sub_id) || reader.remaining() != 0U) {
                return std::nullopt;
            }
            return m;
        }
        case static_cast<std::uint64_t>(WireMessageType::Policy): {
            if (arr_len != 2ULL) {
                return std::nullopt;
            }
            std::uint64_t map_len = 0;
            if (!reader.read_head(detail::kMajorMap, map_len) || map_len > 16ULL) {
                return std::nullopt;
            }
            PolicyMessage m{};
            std::uint64_t min_key = 0;
            for (std::uint64_t i = 0; i < map_len; ++i) {
                std::uint64_t raw_type = 0;
                std::uint64_t diff = 0;
                if (!reader.read_uint(raw_type) || raw_type < min_key ||
                    !is_valid_event_type(raw_type) || !reader.read_uint(diff) || diff > 256ULL) {
                    return std::nullopt;
                }
                min_key = raw_type + 1ULL;
                m.min_pow[static_cast<EventType>(raw_type)] = static_cast<std::uint32_t>(diff);
            }
            if (reader.remaining() != 0U) {
                return std::nullopt;
            }
            return m;
        }
        default:
            return std::nullopt;
    }
}

}  // namespace redoit::protocol_core
