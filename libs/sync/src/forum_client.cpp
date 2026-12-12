#include "sync/forum_client.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "protocol_core/hash.hpp"
#include "protocol_core/pow.hpp"
#include "protocol_core/ranking.hpp"
#include "protocol_core/wire.hpp"
#include "protocol_core/wot.hpp"
#include "sync/relay_client.hpp"

namespace redoit::sync {

namespace {

using namespace redoit::protocol_core;

[[nodiscard]] std::uint64_t unix_now_seconds() noexcept {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(now).count());
}

[[nodiscard]] std::string_view trim_sv(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' ||
                           sv.front() == '\n')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' ||
                           sv.back() == '\n')) {
        sv.remove_suffix(1U);
    }
    return sv;
}

[[nodiscard]] RelayEndpoint parse_single_endpoint(std::string_view spec) {
    const std::size_t colon = spec.rfind(':');
    if (colon == std::string_view::npos || colon == 0U || colon + 1U >= spec.size()) {
        throw std::runtime_error(
            "Invalid relay endpoint (expected HOST:PORT): " + std::string(spec));
    }
    const std::string host(spec.substr(0, colon));
    const std::string port_text(spec.substr(colon + 1U));
    std::size_t idx = 0;
    const unsigned long port_ul = std::stoul(port_text, &idx);
    if (idx != port_text.size() || port_ul == 0UL || port_ul > 65535UL) {
        throw std::runtime_error("Invalid relay port: " + std::string(spec));
    }
    return RelayEndpoint{.host = host, .port = static_cast<std::uint16_t>(port_ul)};
}

struct VerifiedItem {
    Event event;
    Hash32 id{};
    std::uint64_t median_t_relay = 0;
};

[[nodiscard]] std::size_t build_comment_tree(
    const Hash32& parent_id,
    const std::map<Hash32, std::vector<VerifiedItem>>& children_map,
    const std::set<Hash32>& hidden_events,
    const std::set<Hash32>& banned_users,
    std::vector<CommentView>& out_replies) {
    const auto it = children_map.find(parent_id);
    if (it == children_map.end()) {
        return 0U;
    }

    std::vector<const VerifiedItem*> sorted;
    sorted.reserve(it->second.size());
    for (const auto& item : it->second) {
        sorted.push_back(&item);
    }
    std::sort(sorted.begin(), sorted.end(), [](const VerifiedItem* a, const VerifiedItem* b) {
        return std::tie(a->median_t_relay, a->id) < std::tie(b->median_t_relay, b->id);
    });

    std::size_t count = 0U;
    for (const VerifiedItem* item : sorted) {
        if (hidden_events.contains(item->id) || banned_users.contains(item->event.author_id)) {
            continue;
        }
        const auto cp = decode_comment_payload(item->event.payload);
        if (!cp.has_value()) {
            continue;
        }

        CommentView node{};
        node.id = item->id;
        node.author_id = item->event.author_id;
        node.parent_id = parent_id;
        node.t_eff = item->median_t_relay;
        node.body = cp->body;
        ++count;
        count += build_comment_tree(
            node.id,
            children_map,
            hidden_events,
            banned_users,
            node.replies);
        out_replies.push_back(std::move(node));
    }
    return count;
}

}  // namespace

std::filesystem::path default_identity_path() {
    const char* home = std::getenv("HOME");
    if (home != nullptr && std::string_view(home) != "") {
        return std::filesystem::path(home) / ".redoit" / "identity.key";
    }
    return std::filesystem::path("redoit.key");
}

std::vector<RelayEndpoint> parse_relay_list(std::string_view comma_separated) {
    std::vector<RelayEndpoint> out;
    std::size_t start = 0;
    while (start <= comma_separated.size()) {
        const std::size_t comma = comma_separated.find(',', start);
        const std::size_t len = (comma == std::string_view::npos)
                                    ? (comma_separated.size() - start)
                                    : (comma - start);
        const std::string_view part = trim_sv(comma_separated.substr(start, len));
        if (!part.empty()) {
            out.push_back(parse_single_endpoint(part));
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1U;
    }
    if (out.empty()) {
        throw std::runtime_error("At least one relay endpoint (HOST:PORT) is required");
    }
    return out;
}

Hash32 resolve_community_id(std::string_view name_or_hex) {
    const std::string_view trimmed = trim_sv(name_or_hex);
    if (trimmed.empty()) {
        throw std::runtime_error("Community name or hex ID cannot be empty");
    }
    if (const auto parsed = parse_hash32_hex(trimmed)) {
        return *parsed;
    }
    return sha256(std::as_bytes(std::span{trimmed.data(), trimmed.size()}));
}

std::optional<Hash32> parse_hash32_hex(std::string_view hex) {
    const std::string_view trimmed = trim_sv(hex);
    if (trimmed.size() != 64U) {
        return std::nullopt;
    }
    const auto bytes = from_hex(trimmed);
    if (!bytes.has_value() || bytes->size() != 32U) {
        return std::nullopt;
    }
    Hash32 out{};
    std::copy_n(bytes->begin(), out.size(), out.begin());
    return out;
}

void save_identity_file(const std::filesystem::path& path, const Identity& id) {
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    const auto bytes = serialize_identity(id);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Failed to open identity file for writing: " + path.string());
    }
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        throw std::runtime_error("Failed to write identity file: " + path.string());
    }
}

Identity load_identity_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("Identity file not found: " + path.string());
    }
    const auto size = in.tellg();
    if (size <= 0) {
        throw std::runtime_error("Identity file is empty: " + path.string());
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    const auto id = deserialize_identity(bytes);
    if (!id.has_value()) {
        throw std::runtime_error("Corrupt identity file: " + path.string());
    }
    return *id;
}

std::optional<Identity> try_load_identity_file(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) {
        return std::nullopt;
    }
    return load_identity_file(path);
}

PublishOutcome publish_event(
    Event ev,
    const Identity& id,
    std::span<const RelayEndpoint> relays) {
    if (relays.empty()) {
        throw std::runtime_error("No relays provided");
    }

    std::vector<RelayClient> clients;
    clients.reserve(relays.size());
    std::uint32_t max_pow = 0U;

    for (const auto& ep : relays) {
        auto client = RelayClient::connect(ep.host, ep.port);
        max_pow = std::max(max_pow, client.required_pow(ev.type));
        clients.push_back(std::move(client));
    }

    const auto mined = mine_pow(ev, max_pow);
    if (!mined.found) {
        throw std::runtime_error("Failed to mine PoW nonce");
    }
    sign_event(ev, id.subkey.private_key);

    PublishOutcome outcome{};
    outcome.event_id = compute_event_id(ev);
    outcome.total_relays = relays.size();

    for (std::size_t i = 0; i < clients.size(); ++i) {
        const auto ack = clients[i].publish(ev);
        if (ack.accepted) {
            ++outcome.accepted_relays;
        }
        outcome.relay_reports.push_back(
            relays[i].host + ":" + std::to_string(relays[i].port) + " -> " +
            (ack.accepted ? "ACCEPTED" : "REJECTED") + " (" + ack.reason + ")");
    }

    if (outcome.accepted_relays == 0U) {
        throw std::runtime_error(
            "Rejected by all relays: " +
            (outcome.relay_reports.empty() ? std::string("unknown") : outcome.relay_reports[0]));
    }
    return outcome;
}

PublishOutcome register_identity(
    const Identity& id,
    std::span<const RelayEndpoint> relays) {
    const Event ev = make_delegation_event(id, unix_now_seconds());
    return publish_event(ev, id, relays);
}

PublishOutcome revoke_current_subkey(
    const Identity& id,
    std::span<const RelayEndpoint> relays) {
    const Event ev = make_revocation_event(id, key_id(id.subkey.public_key), unix_now_seconds());
    return publish_event(ev, id, relays);
}

PublishOutcome publish_post(
    const Identity& id,
    std::span<const RelayEndpoint> relays,
    const Hash32& community_id,
    std::string title,
    std::string body) {
    if (trim_sv(title).empty()) {
        throw std::runtime_error("Post title cannot be empty");
    }
    Event ev{};
    ev.type = EventType::Post;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.community_id = community_id;
    ev.t_client = unix_now_seconds();
    ev.payload = encode_post_payload(PostPayload{.title = std::move(title), .body = std::move(body)});
    return publish_event(std::move(ev), id, relays);
}

PublishOutcome publish_comment(
    const Identity& id,
    std::span<const RelayEndpoint> relays,
    const Hash32& community_id,
    const Hash32& parent_id,
    std::string body) {
    if (trim_sv(body).empty()) {
        throw std::runtime_error("Comment body cannot be empty");
    }
    Event ev{};
    ev.type = EventType::Comment;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.community_id = community_id;
    ev.parent_id = parent_id;
    ev.t_client = unix_now_seconds();
    ev.payload = encode_comment_payload(CommentPayload{.body = std::move(body)});
    return publish_event(std::move(ev), id, relays);
}

PublishOutcome publish_vote(
    const Identity& id,
    std::span<const RelayEndpoint> relays,
    const Hash32& community_id,
    const Hash32& parent_id,
    std::int8_t value) {
    Event ev{};
    ev.type = EventType::Vote;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.community_id = community_id;
    ev.parent_id = parent_id;
    ev.t_client = unix_now_seconds();
    ev.payload = encode_vote_payload(VotePayload{.value = value});
    return publish_event(std::move(ev), id, relays);
}

PublishOutcome publish_endorse(
    const Identity& id,
    std::span<const RelayEndpoint> relays,
    const Hash32& community_id,
    const Hash32& target_author_id) {
    Event ev{};
    ev.type = EventType::Endorse;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.community_id = community_id;
    ev.t_client = unix_now_seconds();
    ev.payload = encode_endorse_payload(EndorsePayload{.target_author_id = target_author_id});
    return publish_event(std::move(ev), id, relays);
}

PublishOutcome publish_mod_action(
    const Identity& id,
    std::span<const RelayEndpoint> relays,
    const Hash32& community_id,
    ModActionKind action,
    const Hash32& target_id,
    std::string reason) {
    Event ev{};
    ev.type = EventType::ModAction;
    ev.author_id = key_id(id.master.public_key);
    ev.subkey_fp = key_id(id.subkey.public_key);
    ev.community_id = community_id;
    ev.t_client = unix_now_seconds();
    ev.payload = encode_mod_action_payload(ModActionPayload{
        .action = action,
        .target_id = target_id,
        .reason = std::move(reason),
    });
    return publish_event(std::move(ev), id, relays);
}

CommunityFeedView fetch_community_feed(
    std::span<const RelayEndpoint> relays,
    std::string_view community_name_or_hex,
    std::optional<Hash32> wot_anchor) {
    if (relays.empty()) {
        throw std::runtime_error("No relays provided");
    }

    const Hash32 community_id = resolve_community_id(community_name_or_hex);

    struct AggregatedEvent {
        Event event;
        std::vector<std::uint64_t> relay_timestamps;
    };

    std::map<Hash32, AggregatedEvent> raw_by_id;
    std::map<Hash32, Event> delegation_events;
    std::map<Hash32, Event> revocation_events;

    for (const auto& ep : relays) {
        auto client = RelayClient::connect(ep.host, ep.port);

        for (const auto& item : client.fetch(SubscriptionFilter{.type = EventType::Delegation})) {
            delegation_events.try_emplace(compute_event_id(item.event), item.event);
        }
        for (const auto& item : client.fetch(SubscriptionFilter{.type = EventType::Revocation})) {
            revocation_events.try_emplace(compute_event_id(item.event), item.event);
        }
        for (const auto& item : client.fetch(SubscriptionFilter{.community_id = community_id})) {
            const Hash32 id = compute_event_id(item.event);
            auto [it, inserted] = raw_by_id.try_emplace(
                id,
                AggregatedEvent{.event = item.event, .relay_timestamps = {}});
            (void)inserted;
            it->second.relay_timestamps.push_back(item.t_relay);
        }
    }

    using SubkeyKey = std::pair<Hash32, Hash32>;
    std::map<SubkeyKey, PublicKey> active_subkeys;
    std::set<SubkeyKey> revoked_subkeys;

    for (const auto& [id, ev] : delegation_events) {
        (void)id;
        const auto p = decode_delegation_payload(ev.payload);
        if (!p.has_value()) {
            continue;
        }
        if (key_id(p->master_pub) != ev.author_id || key_id(p->subkey_pub) != ev.subkey_fp) {
            continue;
        }
        const Hash32 digest =
            delegation_signing_digest(p->master_pub, p->subkey_pub, p->expires_at);
        if (!verify_bytes(p->master_pub, digest, p->master_sig) ||
            !verify_event_signature(ev, p->subkey_pub)) {
            continue;
        }
        active_subkeys[{ev.author_id, ev.subkey_fp}] = p->subkey_pub;
    }

    for (const auto& [id, ev] : revocation_events) {
        (void)id;
        const auto p = decode_revocation_payload(ev.payload);
        if (!p.has_value() || key_id(p->master_pub) != ev.author_id) {
            continue;
        }
        const Hash32 digest = revocation_signing_digest(p->master_pub, p->revoked_subkey_fp);
        if (!verify_bytes(p->master_pub, digest, p->master_sig)) {
            continue;
        }
        const SubkeyKey revoked{ev.author_id, p->revoked_subkey_fp};
        revoked_subkeys.insert(revoked);
        active_subkeys.erase(revoked);
    }

    std::vector<VerifiedItem> verified;
    verified.reserve(raw_by_id.size());
    for (const auto& [id, agg] : raw_by_id) {
        const SubkeyKey key{agg.event.author_id, agg.event.subkey_fp};
        if (revoked_subkeys.contains(key)) {
            continue;
        }
        const auto sk_it = active_subkeys.find(key);
        if (sk_it == active_subkeys.end() || !verify_event_signature(agg.event, sk_it->second)) {
            continue;
        }
        verified.push_back(VerifiedItem{
            .event = agg.event,
            .id = id,
            .median_t_relay = median_relay_timestamp(agg.relay_timestamps),
        });
    }

    std::vector<EndorseEdge> edges;
    std::vector<VoteRecord> votes;
    std::set<Hash32> hidden_events;
    std::set<Hash32> banned_users;
    std::map<Hash32, std::vector<VerifiedItem>> comment_children;
    std::vector<VerifiedItem> raw_posts;

    for (const auto& item : verified) {
        switch (item.event.type) {
            case EventType::Endorse: {
                if (const auto ep = decode_endorse_payload(item.event.payload)) {
                    edges.push_back({item.event.author_id, ep->target_author_id});
                }
                break;
            }
            case EventType::Vote: {
                if (item.event.parent_id.has_value()) {
                    if (const auto vp = decode_vote_payload(item.event.payload)) {
                        votes.push_back(VoteRecord{
                            .post_id = *item.event.parent_id,
                            .author_id = item.event.author_id,
                            .event_id = item.id,
                            .timestamp = item.median_t_relay,
                            .value = vp->value,
                        });
                    }
                }
                break;
            }
            case EventType::ModAction: {
                if (wot_anchor.has_value() && item.event.author_id == *wot_anchor) {
                    if (const auto mp = decode_mod_action_payload(item.event.payload)) {
                        if (mp->action == ModActionKind::HideEvent) {
                            hidden_events.insert(mp->target_id);
                        } else {
                            banned_users.insert(mp->target_id);
                        }
                    }
                }
                break;
            }
            case EventType::Comment: {
                if (item.event.parent_id.has_value()) {
                    comment_children[*item.event.parent_id].push_back(item);
                }
                break;
            }
            case EventType::Post: {
                raw_posts.push_back(item);
                break;
            }
            default:
                break;
        }
    }

    TrustMap trust;
    if (wot_anchor.has_value()) {
        trust = compute_web_of_trust(*wot_anchor, edges);
    } else {
        for (const auto& v : votes) {
            trust[v.author_id] = 1.0;
        }
    }

    CommunityFeedView view{};
    view.community_label = std::string(trim_sv(community_name_or_hex));
    view.community_id = community_id;
    view.verified_event_count = verified.size();

    for (const auto& item : raw_posts) {
        if (hidden_events.contains(item.id) || banned_users.contains(item.event.author_id)) {
            continue;
        }
        const auto pp = decode_post_payload(item.event.payload);
        if (!pp.has_value()) {
            continue;
        }

        PostView pv{};
        pv.id = item.id;
        pv.author_id = item.event.author_id;
        pv.t_eff = item.median_t_relay;
        pv.title = pp->title;
        pv.body = pp->body;
        pv.weighted_score = compute_weighted_score(pv.id, votes, trust);
        pv.hot_score = compute_hot_score(pv.weighted_score, pv.t_eff);
        pv.comment_count = build_comment_tree(
            pv.id,
            comment_children,
            hidden_events,
            banned_users,
            pv.comments);
        view.posts.push_back(std::move(pv));
    }

    std::sort(view.posts.begin(), view.posts.end(), [](const PostView& a, const PostView& b) {
        if (a.hot_score != b.hot_score) {
            return a.hot_score > b.hot_score;
        }
        return std::tie(a.t_eff, a.id) > std::tie(b.t_eff, b.id);
    });

    return view;
}

}  // namespace redoit::sync
