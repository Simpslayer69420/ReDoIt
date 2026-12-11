#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "net/relay_server.hpp"
#include "protocol_core/crypto.hpp"
#include "protocol_core/hash.hpp"
#include "protocol_core/payload.hpp"
#include "protocol_core/pow.hpp"
#include "protocol_core/ranking.hpp"
#include "protocol_core/wot.hpp"
#include "sync/forum_client.hpp"
#include "sync/relay_client.hpp"

namespace {

using namespace redoit::protocol_core;
using redoit::relay::net::RelayConfig;
using redoit::relay::net::RelayServer;
using redoit::sync::RelayClient;

std::uint64_t now_seconds() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

Event finalize_event(Event ev, const Identity& id, std::uint32_t difficulty) {
    const auto mined = mine_pow(ev, difficulty, 2U);
    EXPECT_TRUE(mined.found);
    sign_event(ev, id.subkey.private_key);
    return ev;
}

class RelayMvpIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<std::uint64_t> counter{0};
        const auto seq = counter.fetch_add(1ULL, std::memory_order_relaxed);
        temp_dir_ = std::filesystem::temp_directory_path() /
                    ("redoit_mvp_test_" + std::to_string(seq));
        std::filesystem::create_directories(temp_dir_);
        db_path_ = temp_dir_ / "relay.db";
    }

    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove_all(temp_dir_, ec);
    }

    std::filesystem::path temp_dir_;
    std::filesystem::path db_path_;
};

TEST_F(RelayMvpIntegrationTest, EndToEndForumFlowDelegationPostCommentVoteWotAndRevocation) {
    RelayConfig cfg{};
    cfg.bind_host = "127.0.0.1";
    cfg.port = 0;
    cfg.db_path = db_path_;
    cfg.worker_threads = 2;
    cfg.verifier_config.min_pow = redoit::relay::verify::make_uniform_pow_policy(8U);

    RelayServer server(cfg);
    server.start();
    const std::uint16_t port = server.bound_port();
    ASSERT_NE(port, 0U);

    auto client = RelayClient::connect("127.0.0.1", port);
    EXPECT_EQ(client.required_pow(EventType::Post), 8U);

    const Identity alice = generate_identity();
    const Identity bob = generate_identity();
    const Hash32 community = sha256(std::as_bytes(std::span{"cpp-protocol", 12}));
    const std::uint64_t ts = now_seconds();

    // 1. Publishing a post without subkey delegation must be rejected.
    Event undelegated_post{};
    undelegated_post.type = EventType::Post;
    undelegated_post.author_id = key_id(alice.master.public_key);
    undelegated_post.subkey_fp = key_id(alice.subkey.public_key);
    undelegated_post.community_id = community;
    undelegated_post.t_client = ts;
    undelegated_post.payload =
        encode_post_payload(PostPayload{.title = "Blocked", .body = "No delegation"});
    undelegated_post = finalize_event(std::move(undelegated_post), alice, 8U);

    const auto rej_ack = client.publish(undelegated_post);
    EXPECT_FALSE(rej_ack.accepted);
    EXPECT_EQ(rej_ack.reason, "subkey_not_delegated");

    // 2. Delegate Alice and Bob subkeys.
    const Event alice_del = finalize_event(make_delegation_event(alice, ts), alice, 8U);
    const Event bob_del = finalize_event(make_delegation_event(bob, ts), bob, 8U);
    EXPECT_TRUE(client.publish(alice_del).accepted);
    EXPECT_TRUE(client.publish(bob_del).accepted);

    // 3. Low PoW must be rejected.
    Event low_pow{};
    low_pow.type = EventType::Post;
    low_pow.author_id = key_id(alice.master.public_key);
    low_pow.subkey_fp = key_id(alice.subkey.public_key);
    low_pow.community_id = community;
    low_pow.t_client = ts;
    low_pow.payload = encode_post_payload(PostPayload{.title = "Low", .body = "PoW"});
    // Deliberately mine 0 bits until we find one with <8 leading zeros
    for (std::uint64_t n = 0; n < 1000ULL; ++n) {
        low_pow.nonce = n;
        if (!meets_pow_difficulty(compute_event_id(low_pow), 8U)) {
            break;
        }
    }
    sign_event(low_pow, alice.subkey.private_key);
    const auto pow_ack = client.publish(low_pow);
    EXPECT_FALSE(pow_ack.accepted);
    EXPECT_EQ(pow_ack.reason, "pow_too_low");

    // 4. Alice publishes a valid Post; Bob comments, endorses, and upvotes.
    Event post{};
    post.type = EventType::Post;
    post.author_id = key_id(alice.master.public_key);
    post.subkey_fp = key_id(alice.subkey.public_key);
    post.community_id = community;
    post.t_client = ts;
    post.payload = encode_post_payload(PostPayload{
        .title = "ReDoIt MVP Live",
        .body = "Deterministic CBOR + Ed25519 + SQLite WAL!",
    });
    post = finalize_event(std::move(post), alice, 8U);
    const Hash32 post_id = compute_event_id(post);
    EXPECT_TRUE(client.publish(post).accepted);

    Event comment{};
    comment.type = EventType::Comment;
    comment.author_id = key_id(bob.master.public_key);
    comment.subkey_fp = key_id(bob.subkey.public_key);
    comment.community_id = community;
    comment.parent_id = post_id;
    comment.t_client = ts;
    comment.payload = encode_comment_payload(CommentPayload{.body = "Ship it!"});
    comment = finalize_event(std::move(comment), bob, 8U);
    EXPECT_TRUE(client.publish(comment).accepted);

    Event endorse{};
    endorse.type = EventType::Endorse;
    endorse.author_id = key_id(alice.master.public_key);
    endorse.subkey_fp = key_id(alice.subkey.public_key);
    endorse.community_id = community;
    endorse.t_client = ts;
    endorse.payload =
        encode_endorse_payload(EndorsePayload{.target_author_id = key_id(bob.master.public_key)});
    endorse = finalize_event(std::move(endorse), alice, 8U);
    EXPECT_TRUE(client.publish(endorse).accepted);

    Event vote{};
    vote.type = EventType::Vote;
    vote.author_id = key_id(bob.master.public_key);
    vote.subkey_fp = key_id(bob.subkey.public_key);
    vote.community_id = community;
    vote.parent_id = post_id;
    vote.t_client = ts;
    vote.payload = encode_vote_payload(VotePayload{.value = 1});
    vote = finalize_event(std::move(vote), bob, 8U);
    EXPECT_TRUE(client.publish(vote).accepted);

    // 5. Fresh client connects, fetches community feed, and computes WoT score.
    auto reader = RelayClient::connect("127.0.0.1", port);
    const auto received = reader.fetch(SubscriptionFilter{.community_id = community});
    EXPECT_EQ(received.size(), 4U);

    std::vector<EndorseEdge> edges;
    std::vector<VoteRecord> votes;
    for (const auto& item : received) {
        if (item.event.type == EventType::Endorse) {
            const auto ep = decode_endorse_payload(item.event.payload);
            ASSERT_TRUE(ep.has_value());
            edges.push_back({item.event.author_id, ep->target_author_id});
        } else if (item.event.type == EventType::Vote && item.event.parent_id.has_value()) {
            const auto vp = decode_vote_payload(item.event.payload);
            ASSERT_TRUE(vp.has_value());
            votes.push_back(VoteRecord{
                .post_id = *item.event.parent_id,
                .author_id = item.event.author_id,
                .event_id = compute_event_id(item.event),
                .timestamp = item.t_relay,
                .value = vp->value,
            });
        }
    }
    const auto trust = compute_web_of_trust(key_id(alice.master.public_key), edges);
    EXPECT_DOUBLE_EQ(compute_weighted_score(post_id, votes, trust), 0.5);

    // 6. Revoke Bob's subkey and verify future events signed by it are rejected.
    const Event bob_rev = finalize_event(
        make_revocation_event(bob, key_id(bob.subkey.public_key), ts),
        bob,
        8U);
    EXPECT_TRUE(client.publish(bob_rev).accepted);

    Event after_revoke{};
    after_revoke.type = EventType::Comment;
    after_revoke.author_id = key_id(bob.master.public_key);
    after_revoke.subkey_fp = key_id(bob.subkey.public_key);
    after_revoke.community_id = community;
    after_revoke.parent_id = post_id;
    after_revoke.t_client = ts + 1ULL;
    after_revoke.payload = encode_comment_payload(CommentPayload{.body = "Should fail"});
    after_revoke = finalize_event(std::move(after_revoke), bob, 8U);

    const auto rev_ack = client.publish(after_revoke);
    EXPECT_FALSE(rev_ack.accepted);
    EXPECT_EQ(rev_ack.reason, "subkey_revoked");

    client.close();
    reader.close();
    server.stop();

    // 7. Restart relay from the same SQLite DB and verify persisted events & revocation survive!
    RelayServer restarted(cfg);
    restarted.start();
    auto reader2 = RelayClient::connect("127.0.0.1", restarted.bound_port());
    const auto persisted = reader2.fetch(SubscriptionFilter{.community_id = community});
    EXPECT_EQ(persisted.size(), 4U);
    const auto rev_ack2 = reader2.publish(after_revoke);
    EXPECT_FALSE(rev_ack2.accepted);
    EXPECT_EQ(rev_ack2.reason, "subkey_revoked");

    reader2.close();
    restarted.stop();
}

TEST_F(RelayMvpIntegrationTest, ForumClientEndToEndFeedModerationAndCommentTree) {
    RelayConfig cfg{};
    cfg.bind_host = "127.0.0.1";
    cfg.port = 0;
    cfg.db_path = db_path_;
    cfg.worker_threads = 2;
    cfg.verifier_config.min_pow = redoit::relay::verify::make_uniform_pow_policy(8U);

    RelayServer server(cfg);
    server.start();
    const std::vector<redoit::sync::RelayEndpoint> relays{
        {.host = "127.0.0.1", .port = server.bound_port()},
    };

    const Identity alice = generate_identity();
    const Identity bob = generate_identity();
    const Hash32 comm = redoit::sync::resolve_community_id("desktop-test");

    EXPECT_EQ(redoit::sync::register_identity(alice, relays).accepted_relays, 1U);
    EXPECT_EQ(redoit::sync::register_identity(bob, relays).accepted_relays, 1U);

    const auto good_post =
        redoit::sync::publish_post(alice, relays, comm, "Good Post", "Hello desktop");
    const auto spam_post =
        redoit::sync::publish_post(bob, relays, comm, "Spam Post", "Should be hidden");

    const auto c1 = redoit::sync::publish_comment(
        bob, relays, comm, good_post.event_id, "Top-level comment");
    const auto c2 = redoit::sync::publish_comment(
        alice, relays, comm, c1.event_id, "Nested reply");
    (void)c2;

    EXPECT_EQ(
        redoit::sync::publish_endorse(alice, relays, comm, key_id(bob.master.public_key))
            .accepted_relays,
        1U);
    EXPECT_EQ(
        redoit::sync::publish_vote(bob, relays, comm, good_post.event_id, 1).accepted_relays,
        1U);
    EXPECT_EQ(
        redoit::sync::publish_mod_action(
            alice,
            relays,
            comm,
            ModActionKind::HideEvent,
            spam_post.event_id,
            "spam")
            .accepted_relays,
        1U);

    const auto feed =
        redoit::sync::fetch_community_feed(relays, "desktop-test", key_id(alice.master.public_key));
    ASSERT_EQ(feed.posts.size(), 1U);
    EXPECT_EQ(feed.posts[0].id, good_post.event_id);
    EXPECT_EQ(feed.posts[0].title, "Good Post");
    EXPECT_DOUBLE_EQ(feed.posts[0].weighted_score, 0.5);
    EXPECT_EQ(feed.posts[0].comment_count, 2U);
    ASSERT_EQ(feed.posts[0].comments.size(), 1U);
    EXPECT_EQ(feed.posts[0].comments[0].body, "Top-level comment");
    ASSERT_EQ(feed.posts[0].comments[0].replies.size(), 1U);
    EXPECT_EQ(feed.posts[0].comments[0].replies[0].body, "Nested reply");

    server.stop();
}

}  // namespace
