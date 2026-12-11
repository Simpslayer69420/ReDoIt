#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "protocol_core/crypto.hpp"
#include "protocol_core/event.hpp"
#include "protocol_core/types.hpp"

namespace redoit::protocol_core {

struct PostPayload {
    std::string title;
    std::string body;

    bool operator==(const PostPayload&) const = default;
};

struct CommentPayload {
    std::string body;

    bool operator==(const CommentPayload&) const = default;
};

struct VotePayload {
    std::int8_t value = 0;  // +1 upvote, -1 downvote, 0 cancel

    bool operator==(const VotePayload&) const = default;
};

struct EndorsePayload {
    Hash32 target_author_id{};

    bool operator==(const EndorsePayload&) const = default;
};

enum class ModActionKind : std::uint8_t {
    HideEvent = 1,
    BanUser = 2,
};

struct ModActionPayload {
    ModActionKind action = ModActionKind::HideEvent;
    Hash32 target_id{};
    std::string reason;

    bool operator==(const ModActionPayload&) const = default;
};

struct DelegationPayload {
    PublicKey master_pub{};
    PublicKey subkey_pub{};
    std::uint64_t expires_at = 0;  // 0 = no expiry
    Signature64 master_sig{};

    bool operator==(const DelegationPayload&) const = default;
};

struct RevocationPayload {
    PublicKey master_pub{};
    Hash32 revoked_subkey_fp{};
    Signature64 master_sig{};

    bool operator==(const RevocationPayload&) const = default;
};

[[nodiscard]] std::vector<std::byte> encode_post_payload(const PostPayload& p);
[[nodiscard]] std::optional<PostPayload> decode_post_payload(std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> encode_comment_payload(const CommentPayload& p);
[[nodiscard]] std::optional<CommentPayload> decode_comment_payload(std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> encode_vote_payload(const VotePayload& p);
[[nodiscard]] std::optional<VotePayload> decode_vote_payload(std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> encode_endorse_payload(const EndorsePayload& p);
[[nodiscard]] std::optional<EndorsePayload> decode_endorse_payload(std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> encode_mod_action_payload(const ModActionPayload& p);
[[nodiscard]] std::optional<ModActionPayload> decode_mod_action_payload(
    std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> encode_delegation_payload(const DelegationPayload& p);
[[nodiscard]] std::optional<DelegationPayload> decode_delegation_payload(
    std::span<const std::byte> bytes);

[[nodiscard]] std::vector<std::byte> encode_revocation_payload(const RevocationPayload& p);
[[nodiscard]] std::optional<RevocationPayload> decode_revocation_payload(
    std::span<const std::byte> bytes);

/**
 * Builds an unsigned DELEGATION event with a valid Master Key signature over
 * delegation_signing_digest(master_pub, subkey_pub, expires_at).
 */
[[nodiscard]] Event make_delegation_event(
    const Identity& id,
    std::uint64_t t_client,
    std::uint64_t expires_at = 0);

/**
 * Builds an unsigned REVOCATION event with a valid Master Key signature over
 * revocation_signing_digest(master_pub, revoked_subkey_fp).
 */
[[nodiscard]] Event make_revocation_event(
    const Identity& id,
    const Hash32& revoked_subkey_fp,
    std::uint64_t t_client);

}  // namespace redoit::protocol_core
