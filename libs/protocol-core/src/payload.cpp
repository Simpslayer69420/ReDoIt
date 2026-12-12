#include "protocol_core/payload.hpp"

#include <algorithm>

#include "cbor_detail.hpp"

namespace redoit::protocol_core {

namespace {

template <std::size_t N>
[[nodiscard]] bool copy_fixed(std::span<const std::byte> src, std::array<std::byte, N>& dst) noexcept {
    if (src.size() != N) {
        return false;
    }
    std::copy_n(src.begin(), N, dst.begin());
    return true;
}

[[nodiscard]] std::uint64_t encode_vote_value(std::int8_t value) noexcept {
    if (value > 0) {
        return 1ULL;
    }
    if (value < 0) {
        return 2ULL;
    }
    return 0ULL;
}

}  // namespace

std::vector<std::byte> encode_post_payload(const PostPayload& p) {
    std::vector<std::byte> out;
    detail::append_head(out, detail::kMajorMap, 2ULL);
    detail::append_uint(out, 0ULL);
    detail::append_tstr(out, p.title);
    detail::append_uint(out, 1ULL);
    detail::append_tstr(out, p.body);
    return out;
}

std::optional<PostPayload> decode_post_payload(std::span<const std::byte> bytes) {
    detail::StrictCborReader reader(bytes);
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len != 2ULL) {
        return std::nullopt;
    }
    PostPayload p{};
    std::uint64_t k = 0;
    if (!reader.read_uint(k) || k != 0ULL || !reader.read_tstr(p.title)) {
        return std::nullopt;
    }
    if (!reader.read_uint(k) || k != 1ULL || !reader.read_tstr(p.body)) {
        return std::nullopt;
    }
    if (reader.remaining() != 0U) {
        return std::nullopt;
    }
    return p;
}

std::vector<std::byte> encode_comment_payload(const CommentPayload& p) {
    std::vector<std::byte> out;
    detail::append_head(out, detail::kMajorMap, 1ULL);
    detail::append_uint(out, 0ULL);
    detail::append_tstr(out, p.body);
    return out;
}

std::optional<CommentPayload> decode_comment_payload(std::span<const std::byte> bytes) {
    detail::StrictCborReader reader(bytes);
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len != 1ULL) {
        return std::nullopt;
    }
    CommentPayload p{};
    std::uint64_t k = 0;
    if (!reader.read_uint(k) || k != 0ULL || !reader.read_tstr(p.body)) {
        return std::nullopt;
    }
    if (reader.remaining() != 0U) {
        return std::nullopt;
    }
    return p;
}

std::vector<std::byte> encode_vote_payload(const VotePayload& p) {
    std::vector<std::byte> out;
    detail::append_head(out, detail::kMajorMap, 1ULL);
    detail::append_uint(out, 0ULL);
    detail::append_uint(out, encode_vote_value(p.value));
    return out;
}

std::optional<VotePayload> decode_vote_payload(std::span<const std::byte> bytes) {
    detail::StrictCborReader reader(bytes);
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len != 1ULL) {
        return std::nullopt;
    }
    std::uint64_t k = 0;
    std::uint64_t raw = 0;
    if (!reader.read_uint(k) || k != 0ULL || !reader.read_uint(raw)) {
        return std::nullopt;
    }
    if (reader.remaining() != 0U || raw > 2ULL) {
        return std::nullopt;
    }
    VotePayload p{};
    if (raw == 1ULL) {
        p.value = 1;
    } else if (raw == 2ULL) {
        p.value = -1;
    } else {
        p.value = 0;
    }
    return p;
}

std::vector<std::byte> encode_endorse_payload(const EndorsePayload& p) {
    std::vector<std::byte> out;
    detail::append_head(out, detail::kMajorMap, 1ULL);
    detail::append_uint(out, 0ULL);
    detail::append_bstr(out, p.target_author_id);
    return out;
}

std::optional<EndorsePayload> decode_endorse_payload(std::span<const std::byte> bytes) {
    detail::StrictCborReader reader(bytes);
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len != 1ULL) {
        return std::nullopt;
    }
    std::uint64_t k = 0;
    std::span<const std::byte> target;
    if (!reader.read_uint(k) || k != 0ULL || !reader.read_bstr(target)) {
        return std::nullopt;
    }
    EndorsePayload p{};
    if (!copy_fixed(target, p.target_author_id) || reader.remaining() != 0U) {
        return std::nullopt;
    }
    return p;
}

std::vector<std::byte> encode_mod_action_payload(const ModActionPayload& p) {
    std::vector<std::byte> out;
    detail::append_head(out, detail::kMajorMap, 3ULL);
    detail::append_uint(out, 0ULL);
    detail::append_uint(out, static_cast<std::uint64_t>(p.action));
    detail::append_uint(out, 1ULL);
    detail::append_bstr(out, p.target_id);
    detail::append_uint(out, 2ULL);
    detail::append_tstr(out, p.reason);
    return out;
}

std::optional<ModActionPayload> decode_mod_action_payload(std::span<const std::byte> bytes) {
    detail::StrictCborReader reader(bytes);
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len != 3ULL) {
        return std::nullopt;
    }
    std::uint64_t k = 0;
    std::uint64_t raw_action = 0;
    std::span<const std::byte> target;
    ModActionPayload p{};
    if (!reader.read_uint(k) || k != 0ULL || !reader.read_uint(raw_action)) {
        return std::nullopt;
    }
    if (raw_action != static_cast<std::uint64_t>(ModActionKind::HideEvent) &&
        raw_action != static_cast<std::uint64_t>(ModActionKind::BanUser)) {
        return std::nullopt;
    }
    p.action = static_cast<ModActionKind>(raw_action);

    if (!reader.read_uint(k) || k != 1ULL || !reader.read_bstr(target) ||
        !copy_fixed(target, p.target_id)) {
        return std::nullopt;
    }
    if (!reader.read_uint(k) || k != 2ULL || !reader.read_tstr(p.reason)) {
        return std::nullopt;
    }
    if (reader.remaining() != 0U) {
        return std::nullopt;
    }
    return p;
}

std::vector<std::byte> encode_delegation_payload(const DelegationPayload& p) {
    std::vector<std::byte> out;
    detail::append_head(out, detail::kMajorMap, 4ULL);
    detail::append_uint(out, 0ULL);
    detail::append_bstr(out, p.master_pub);
    detail::append_uint(out, 1ULL);
    detail::append_bstr(out, p.subkey_pub);
    detail::append_uint(out, 2ULL);
    detail::append_uint(out, p.expires_at);
    detail::append_uint(out, 3ULL);
    detail::append_bstr(out, p.master_sig);
    return out;
}

std::optional<DelegationPayload> decode_delegation_payload(std::span<const std::byte> bytes) {
    detail::StrictCborReader reader(bytes);
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len != 4ULL) {
        return std::nullopt;
    }
    DelegationPayload p{};
    std::uint64_t k = 0;
    std::span<const std::byte> span;

    if (!reader.read_uint(k) || k != 0ULL || !reader.read_bstr(span) ||
        !copy_fixed(span, p.master_pub)) {
        return std::nullopt;
    }
    if (!reader.read_uint(k) || k != 1ULL || !reader.read_bstr(span) ||
        !copy_fixed(span, p.subkey_pub)) {
        return std::nullopt;
    }
    if (!reader.read_uint(k) || k != 2ULL || !reader.read_uint(p.expires_at)) {
        return std::nullopt;
    }
    if (!reader.read_uint(k) || k != 3ULL || !reader.read_bstr(span) ||
        !copy_fixed(span, p.master_sig)) {
        return std::nullopt;
    }
    if (reader.remaining() != 0U) {
        return std::nullopt;
    }
    return p;
}

std::vector<std::byte> encode_revocation_payload(const RevocationPayload& p) {
    std::vector<std::byte> out;
    detail::append_head(out, detail::kMajorMap, 3ULL);
    detail::append_uint(out, 0ULL);
    detail::append_bstr(out, p.master_pub);
    detail::append_uint(out, 1ULL);
    detail::append_bstr(out, p.revoked_subkey_fp);
    detail::append_uint(out, 2ULL);
    detail::append_bstr(out, p.master_sig);
    return out;
}

std::optional<RevocationPayload> decode_revocation_payload(std::span<const std::byte> bytes) {
    detail::StrictCborReader reader(bytes);
    std::uint64_t map_len = 0;
    if (!reader.read_head(detail::kMajorMap, map_len) || map_len != 3ULL) {
        return std::nullopt;
    }
    RevocationPayload p{};
    std::uint64_t k = 0;
    std::span<const std::byte> span;

    if (!reader.read_uint(k) || k != 0ULL || !reader.read_bstr(span) ||
        !copy_fixed(span, p.master_pub)) {
        return std::nullopt;
    }
    if (!reader.read_uint(k) || k != 1ULL || !reader.read_bstr(span) ||
        !copy_fixed(span, p.revoked_subkey_fp)) {
        return std::nullopt;
    }
    if (!reader.read_uint(k) || k != 2ULL || !reader.read_bstr(span) ||
        !copy_fixed(span, p.master_sig)) {
        return std::nullopt;
    }
    if (reader.remaining() != 0U) {
        return std::nullopt;
    }
    return p;
}

Event make_delegation_event(
    const Identity& id,
    std::uint64_t t_client,
    std::uint64_t expires_at) {
    const Hash32 digest =
        delegation_signing_digest(id.master.public_key, id.subkey.public_key, expires_at);
    DelegationPayload payload{
        .master_pub = id.master.public_key,
        .subkey_pub = id.subkey.public_key,
        .expires_at = expires_at,
        .master_sig = sign_bytes(id.master.private_key, digest),
    };

    Event ev{};
    ev.type = EventType::Delegation;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.t_client = t_client;
    ev.payload = encode_delegation_payload(payload);
    return ev;
}

Event make_revocation_event(
    const Identity& id,
    const Hash32& revoked_subkey_fp,
    std::uint64_t t_client) {
    const Hash32 digest = revocation_signing_digest(id.master.public_key, revoked_subkey_fp);
    RevocationPayload payload{
        .master_pub = id.master.public_key,
        .revoked_subkey_fp = revoked_subkey_fp,
        .master_sig = sign_bytes(id.master.private_key, digest),
    };

    Event ev{};
    ev.type = EventType::Revocation;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.t_client = t_client;
    ev.payload = encode_revocation_payload(payload);
    return ev;
}

}  // namespace redoit::protocol_core
