#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include "protocol_core/cbor.hpp"
#include "protocol_core/hash.hpp"
#include "storage/event_store.hpp"

namespace {

using redoit::protocol_core::Event;
using redoit::protocol_core::EventType;
using redoit::protocol_core::Hash32;
using redoit::relay::storage::EventStore;
using redoit::relay::storage::StoredEvent;

Hash32 make_hash(std::uint8_t seed) {
    Hash32 h{};
    h.fill(static_cast<std::byte>(seed));
    return h;
}

StoredEvent make_stored_event(
    std::uint8_t id_seed,
    EventType type,
    std::uint8_t author_seed,
    std::optional<Hash32> community_id,
    std::optional<Hash32> parent_id,
    std::uint64_t t_relay) {
    Event ev{};
    ev.type = type;
    ev.author_id = make_hash(author_seed);
    ev.subkey_fp = make_hash(0x99U);
    ev.community_id = community_id;
    ev.parent_id = parent_id;
    ev.t_client = t_relay;
    ev.nonce = id_seed;

    StoredEvent stored{};
    stored.id = make_hash(id_seed);
    stored.type = type;
    stored.author_id = ev.author_id;
    stored.community_id = community_id;
    stored.parent_id = parent_id;
    stored.t_client = t_relay;
    stored.t_relay = t_relay;
    stored.raw_cbor = redoit::protocol_core::encode_event_signed(ev);
    return stored;
}

class RelayStorageTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<std::uint64_t> counter{0};
        const auto id = counter.fetch_add(1ULL, std::memory_order_relaxed);
        temp_dir_ = std::filesystem::temp_directory_path() /
                    ("redoit_relay_test_" + std::to_string(id));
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

TEST_F(RelayStorageTest, OpensInWalModeAndSupportsBatchInsertAndQueries) {
    auto store = EventStore::open(db_path_);
    EXPECT_EQ(store.journal_mode(), "wal");

    const Hash32 community = make_hash(0xC0U);
    const Hash32 root_post_id = make_hash(0x01U);

    const auto post1 = make_stored_event(0x01U, EventType::Post, 0xA1U, community, std::nullopt, 1000ULL);
    const auto post2 = make_stored_event(0x02U, EventType::Post, 0xA2U, community, std::nullopt, 2000ULL);
    const auto comment1 = make_stored_event(0x03U, EventType::Comment, 0xA2U, community, root_post_id, 1500ULL);
    const auto comment2 = make_stored_event(0x04U, EventType::Comment, 0xA1U, community, root_post_id, 1800ULL);

    const std::vector<StoredEvent> batch{post1, post2, comment1, comment2};
    EXPECT_EQ(store.insert_batch(batch), 4U);
    // Re-inserting duplicates must be ignored cleanly.
    EXPECT_EQ(store.insert_batch(batch), 0U);

    const auto fetched = store.get_by_id(root_post_id);
    ASSERT_TRUE(fetched.has_value());
    EXPECT_EQ(*fetched, post1);

    // Community feed ordered by t_relay DESC
    const auto feed = store.query_community_feed(community, 1200ULL, 10U);
    ASSERT_EQ(feed.size(), 3U);
    EXPECT_EQ(feed[0].id, post2.id);
    EXPECT_EQ(feed[1].id, comment2.id);
    EXPECT_EQ(feed[2].id, comment1.id);

    // Thread children ordered by t_relay ASC
    const auto children = store.query_thread_children(root_post_id, 10U);
    ASSERT_EQ(children.size(), 2U);
    EXPECT_EQ(children[0].id, comment1.id);
    EXPECT_EQ(children[1].id, comment2.id);

    // Author + type lookup ordered by t_relay DESC
    const auto author_posts = store.query_by_author_type(make_hash(0xA1U), EventType::Post, 10U);
    ASSERT_EQ(author_posts.size(), 1U);
    EXPECT_EQ(author_posts[0].id, post1.id);
}

TEST_F(RelayStorageTest, PrunePreservesStructuralAndSponsoredEvents) {
    auto store = EventStore::open(db_path_);

    const Hash32 normal_comm = make_hash(0x10U);
    const Hash32 sponsored_comm = make_hash(0x20U);

    const auto old_post = make_stored_event(0x01U, EventType::Post, 0xA1U, normal_comm, std::nullopt, 100ULL);
    const auto old_null_comm = make_stored_event(0x02U, EventType::Post, 0xA1U, std::nullopt, std::nullopt, 100ULL);
    const auto old_sponsored = make_stored_event(0x03U, EventType::Post, 0xA1U, sponsored_comm, std::nullopt, 100ULL);
    const auto old_mod = make_stored_event(0x04U, EventType::ModAction, 0xA1U, normal_comm, std::nullopt, 100ULL);
    const auto old_relay_list = make_stored_event(0x05U, EventType::RelayList, 0xA1U, normal_comm, std::nullopt, 100ULL);
    const auto old_delegation = make_stored_event(0x06U, EventType::Delegation, 0xA1U, std::nullopt, std::nullopt, 100ULL);
    const auto old_revocation = make_stored_event(0x07U, EventType::Revocation, 0xA1U, std::nullopt, std::nullopt, 100ULL);
    const auto fresh_post = make_stored_event(0x08U, EventType::Post, 0xA1U, normal_comm, std::nullopt, 500ULL);

    const std::vector<StoredEvent> all{
        old_post,
        old_null_comm,
        old_sponsored,
        old_mod,
        old_relay_list,
        old_delegation,
        old_revocation,
        fresh_post,
    };
    ASSERT_EQ(store.insert_batch(all), 8U);

    const std::vector<Hash32> sponsored{sponsored_comm};
    const std::size_t deleted = store.prune_expired(300ULL, sponsored);
    EXPECT_EQ(deleted, 2U);

    EXPECT_FALSE(store.get_by_id(old_post.id).has_value());
    EXPECT_FALSE(store.get_by_id(old_null_comm.id).has_value());
    EXPECT_TRUE(store.get_by_id(old_sponsored.id).has_value());
    EXPECT_TRUE(store.get_by_id(old_mod.id).has_value());
    EXPECT_TRUE(store.get_by_id(old_relay_list.id).has_value());
    EXPECT_TRUE(store.get_by_id(old_delegation.id).has_value());
    EXPECT_TRUE(store.get_by_id(old_revocation.id).has_value());
    EXPECT_TRUE(store.get_by_id(fresh_post.id).has_value());
}

}  // namespace
