#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "protocol_core/types.hpp"
#include "protocol_core/wire.hpp"

struct sqlite3;

namespace redoit::relay::storage {

struct StoredEvent {
    protocol_core::Hash32 id{};
    protocol_core::EventType type = protocol_core::EventType::Post;
    protocol_core::Hash32 author_id{};
    std::optional<protocol_core::Hash32> community_id;
    std::optional<protocol_core::Hash32> parent_id;
    std::uint64_t t_client = 0;
    std::uint64_t t_relay = 0;
    std::vector<std::byte> raw_cbor;

    bool operator==(const StoredEvent&) const = default;
};

/**
 * SQLite 3 (WAL mode) persistent store for verified relay events.
 */
class EventStore {
public:
    ~EventStore();
    EventStore(EventStore&&) noexcept;
    EventStore& operator=(EventStore&&) noexcept;
    EventStore(const EventStore&) = delete;
    EventStore& operator=(const EventStore&) = delete;

    /**
     * Opens (or creates) the SQLite database in WAL mode and initializes schema/indexes.
     */
    [[nodiscard]] static EventStore open(const std::filesystem::path& db_path);

    /**
     * Returns the active SQLite journal_mode (e.g., "wal").
     */
    [[nodiscard]] std::string journal_mode() const;

    /**
     * Inserts a batch of verified events in a single SQLite transaction using INSERT OR IGNORE.
     * Returns the number of newly inserted rows.
     */
    std::size_t insert_batch(std::span<const StoredEvent> events);

    /**
     * Fetches a single event by its 32-byte ID, or std::nullopt if not present.
     */
    [[nodiscard]] std::optional<StoredEvent> get_by_id(const protocol_core::Hash32& id) const;

    /**
     * Queries events in a community with t_relay >= since_t_relay ordered by t_relay DESC, id.
     */
    [[nodiscard]] std::vector<StoredEvent> query_community_feed(
        const protocol_core::Hash32& community_id,
        std::uint64_t since_t_relay,
        std::size_t limit) const;

    /**
     * Queries direct children of parent_id ordered by t_relay ASC.
     */
    [[nodiscard]] std::vector<StoredEvent> query_thread_children(
        const protocol_core::Hash32& parent_id,
        std::size_t limit) const;

    /**
     * Queries events by author_id and type ordered by t_relay DESC.
     */
    [[nodiscard]] std::vector<StoredEvent> query_by_author_type(
        const protocol_core::Hash32& author_id,
        protocol_core::EventType type,
        std::size_t limit) const;

    /**
     * Queries events by type ordered chronologically (t_relay ASC) for startup hydration.
     */
    [[nodiscard]] std::vector<StoredEvent> query_by_type(
        protocol_core::EventType type,
        std::size_t limit) const;

    /**
     * Queries events matching a subscription filter ordered chronologically (t_relay ASC).
     */
    [[nodiscard]] std::vector<StoredEvent> query_filter(
        const protocol_core::SubscriptionFilter& filter) const;

    /**
     * Deletes events older than cutoff_t_relay unless they are structural events
     * (MOD_ACTION, RELAY_LIST, DELEGATION, REVOCATION) or belong to sponsored_communities.
     * Returns the number of deleted rows.
     */
    std::size_t prune_expired(
        std::uint64_t cutoff_t_relay,
        std::span<const protocol_core::Hash32> sponsored_communities);

private:
    struct DbDeleter {
        void operator()(sqlite3* db) const noexcept;
    };

    explicit EventStore(std::unique_ptr<sqlite3, DbDeleter> db) noexcept;

    std::unique_ptr<sqlite3, DbDeleter> db_;
};

}  // namespace redoit::relay::storage
