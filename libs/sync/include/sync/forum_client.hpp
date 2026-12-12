#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "protocol_core/crypto.hpp"
#include "protocol_core/event.hpp"
#include "protocol_core/payload.hpp"
#include "protocol_core/types.hpp"

namespace redoit::sync {

struct RelayEndpoint {
    std::string host;
    std::uint16_t port = 8080;

    bool operator==(const RelayEndpoint&) const = default;
};

struct PublishOutcome {
    protocol_core::Hash32 event_id{};
    std::size_t accepted_relays = 0;
    std::size_t total_relays = 0;
    std::vector<std::string> relay_reports;
};

struct CommentView {
    protocol_core::Hash32 id{};
    protocol_core::Hash32 author_id{};
    protocol_core::Hash32 parent_id{};
    std::uint64_t t_eff = 0;
    std::string body;
    std::vector<CommentView> replies;
};

struct PostView {
    protocol_core::Hash32 id{};
    protocol_core::Hash32 author_id{};
    std::uint64_t t_eff = 0;
    std::string title;
    std::string body;
    double weighted_score = 0.0;
    double hot_score = 0.0;
    std::size_t comment_count = 0;
    std::vector<CommentView> comments;
};

struct CommunityFeedView {
    std::string community_label;
    protocol_core::Hash32 community_id{};
    std::size_t verified_event_count = 0;
    std::vector<PostView> posts;
};

[[nodiscard]] std::filesystem::path default_identity_path();

[[nodiscard]] std::vector<RelayEndpoint> parse_relay_list(std::string_view comma_separated);

[[nodiscard]] protocol_core::Hash32 resolve_community_id(std::string_view name_or_hex);

[[nodiscard]] std::optional<protocol_core::Hash32> parse_hash32_hex(std::string_view hex);

void save_identity_file(const std::filesystem::path& path, const protocol_core::Identity& id);

[[nodiscard]] protocol_core::Identity load_identity_file(const std::filesystem::path& path);

[[nodiscard]] std::optional<protocol_core::Identity> try_load_identity_file(
    const std::filesystem::path& path);

[[nodiscard]] PublishOutcome publish_event(
    protocol_core::Event ev,
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays);

[[nodiscard]] PublishOutcome register_identity(
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays);

[[nodiscard]] PublishOutcome revoke_current_subkey(
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays);

[[nodiscard]] PublishOutcome publish_post(
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays,
    const protocol_core::Hash32& community_id,
    std::string title,
    std::string body);

[[nodiscard]] PublishOutcome publish_comment(
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays,
    const protocol_core::Hash32& community_id,
    const protocol_core::Hash32& parent_id,
    std::string body);

[[nodiscard]] PublishOutcome publish_vote(
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays,
    const protocol_core::Hash32& community_id,
    const protocol_core::Hash32& parent_id,
    std::int8_t value);

[[nodiscard]] PublishOutcome publish_endorse(
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays,
    const protocol_core::Hash32& community_id,
    const protocol_core::Hash32& target_author_id);

[[nodiscard]] PublishOutcome publish_mod_action(
    const protocol_core::Identity& id,
    std::span<const RelayEndpoint> relays,
    const protocol_core::Hash32& community_id,
    protocol_core::ModActionKind action,
    const protocol_core::Hash32& target_id,
    std::string reason);

[[nodiscard]] CommunityFeedView fetch_community_feed(
    std::span<const RelayEndpoint> relays,
    std::string_view community_name_or_hex,
    std::optional<protocol_core::Hash32> wot_anchor);

}  // namespace redoit::sync
