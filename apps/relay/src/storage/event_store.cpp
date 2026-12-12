#include "storage/event_store.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

namespace redoit::relay::storage {

namespace {

struct StmtDeleter {
    void operator()(sqlite3_stmt* stmt) const noexcept {
        sqlite3_finalize(stmt);
    }
};

using UniqueStmt = std::unique_ptr<sqlite3_stmt, StmtDeleter>;

[[noreturn]] void throw_sqlite_error(sqlite3* db, const char* context) {
    const char* msg = db != nullptr ? sqlite3_errmsg(db) : "null sqlite3 handle";
    throw std::runtime_error(std::string(context) + ": " + msg);
}

void exec_sql(sqlite3* db, const char* sql) {
    char* err_msg = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err_msg);
    if (rc != SQLITE_OK) {
        std::string details = err_msg != nullptr ? err_msg : sqlite3_errmsg(db);
        sqlite3_free(err_msg);
        throw std::runtime_error("SQLite exec failed: " + details);
    }
}

[[nodiscard]] UniqueStmt prepare_stmt(sqlite3* db, const char* sql) {
    sqlite3_stmt* raw_stmt = nullptr;
    const int rc = sqlite3_prepare_v2(db, sql, -1, &raw_stmt, nullptr);
    if (rc != SQLITE_OK) {
        throw_sqlite_error(db, "sqlite3_prepare_v2");
    }
    return UniqueStmt(raw_stmt);
}

void bind_hash32(sqlite3* db, sqlite3_stmt* stmt, int col, const protocol_core::Hash32& hash) {
    const int rc = sqlite3_bind_blob(
        stmt,
        col,
        hash.data(),
        static_cast<int>(hash.size()),
        SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) {
        throw_sqlite_error(db, "sqlite3_bind_blob(hash32)");
    }
}

void bind_optional_hash32(
    sqlite3* db,
    sqlite3_stmt* stmt,
    int col,
    const std::optional<protocol_core::Hash32>& hash) {
    if (!hash.has_value()) {
        if (sqlite3_bind_null(stmt, col) != SQLITE_OK) {
            throw_sqlite_error(db, "sqlite3_bind_null");
        }
        return;
    }
    bind_hash32(db, stmt, col, *hash);
}

[[nodiscard]] std::span<const std::byte> column_blob_span(sqlite3_stmt* stmt, int col) {
    const int size = sqlite3_column_bytes(stmt, col);
    if (size <= 0) {
        return {};
    }
    const auto* raw_ptr = static_cast<const std::byte*>(sqlite3_column_blob(stmt, col));
    if (raw_ptr == nullptr) {
        return {};
    }
    return std::span<const std::byte>{raw_ptr, static_cast<std::size_t>(size)};
}

[[nodiscard]] protocol_core::Hash32 read_hash32(sqlite3_stmt* stmt, int col) {
    const auto span = column_blob_span(stmt, col);
    if (span.size() != 32U) {
        throw std::runtime_error("Corrupt 32-byte hash column in SQLite");
    }
    protocol_core::Hash32 out{};
    std::copy_n(span.begin(), out.size(), out.begin());
    return out;
}

[[nodiscard]] std::optional<protocol_core::Hash32> read_optional_hash32(sqlite3_stmt* stmt, int col) {
    if (sqlite3_column_type(stmt, col) == SQLITE_NULL) {
        return std::nullopt;
    }
    return read_hash32(stmt, col);
}

[[nodiscard]] StoredEvent read_event_row(sqlite3_stmt* stmt) {
    StoredEvent ev{};
    ev.id = read_hash32(stmt, 0);

    const auto raw_type = static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 1));
    if (!protocol_core::is_valid_event_type(raw_type)) {
        throw std::runtime_error("Invalid event type stored in SQLite");
    }
    ev.type = static_cast<protocol_core::EventType>(raw_type);
    ev.author_id = read_hash32(stmt, 2);
    ev.community_id = read_optional_hash32(stmt, 3);
    ev.parent_id = read_optional_hash32(stmt, 4);
    ev.t_client = static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 5));
    ev.t_relay = static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 6));

    const auto cbor_span = column_blob_span(stmt, 7);
    ev.raw_cbor.assign(cbor_span.begin(), cbor_span.end());
    return ev;
}

[[nodiscard]] sqlite3_int64 to_sqlite_u64(std::uint64_t value) {
    if (value > static_cast<std::uint64_t>(std::numeric_limits<sqlite3_int64>::max())) {
        throw std::overflow_error("Timestamp exceeds signed 64-bit SQLite integer range");
    }
    return static_cast<sqlite3_int64>(value);
}

[[nodiscard]] sqlite3_int64 to_sqlite_limit(std::size_t limit) {
    const std::size_t clamped = std::min(
        limit,
        static_cast<std::size_t>(std::numeric_limits<sqlite3_int64>::max()));
    return static_cast<sqlite3_int64>(clamped);
}

[[nodiscard]] std::vector<StoredEvent> collect_rows(sqlite3* db, sqlite3_stmt* stmt) {
    std::vector<StoredEvent> rows;
    while (true) {
        const int rc = sqlite3_step(stmt);
        if (rc == SQLITE_ROW) {
            rows.push_back(read_event_row(stmt));
        } else if (rc == SQLITE_DONE) {
            break;
        } else {
            throw_sqlite_error(db, "sqlite3_step");
        }
    }
    return rows;
}

constexpr const char* kSchemaSql = R"sql(
CREATE TABLE IF NOT EXISTS events (
    id            BLOB PRIMARY KEY,
    type          INTEGER NOT NULL,
    author_id     BLOB NOT NULL,
    community_id  BLOB,
    parent_id     BLOB,
    t_client      INTEGER NOT NULL,
    t_relay       INTEGER NOT NULL,
    raw_cbor      BLOB NOT NULL
) WITHOUT ROWID;

CREATE INDEX IF NOT EXISTS idx_community_time ON events (community_id, t_relay DESC, id);
CREATE INDEX IF NOT EXISTS idx_parent ON events (parent_id, type, t_relay ASC);
CREATE INDEX IF NOT EXISTS idx_author_type ON events (author_id, type, t_relay DESC);
)sql";

}  // namespace

void EventStore::DbDeleter::operator()(sqlite3* db) const noexcept {
    if (db != nullptr) {
        sqlite3_close_v2(db);
    }
}

EventStore::EventStore(std::unique_ptr<sqlite3, DbDeleter> db) noexcept
    : db_(std::move(db)) {}

EventStore::~EventStore() = default;
EventStore::EventStore(EventStore&&) noexcept = default;
EventStore& EventStore::operator=(EventStore&&) noexcept = default;

EventStore EventStore::open(const std::filesystem::path& db_path) {
    sqlite3* raw_db = nullptr;
    const int rc = sqlite3_open_v2(
        db_path.c_str(),
        &raw_db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
        nullptr);

    std::unique_ptr<sqlite3, DbDeleter> db(raw_db);
    if (rc != SQLITE_OK || !db) {
        throw_sqlite_error(db.get(), "sqlite3_open_v2");
    }

    exec_sql(db.get(), "PRAGMA journal_mode=WAL;");
    exec_sql(db.get(), "PRAGMA synchronous=NORMAL;");
    exec_sql(db.get(), "PRAGMA foreign_keys=ON;");
    exec_sql(db.get(), kSchemaSql);

    return EventStore(std::move(db));
}

std::string EventStore::journal_mode() const {
    auto stmt = prepare_stmt(db_.get(), "PRAGMA journal_mode;");
    const int rc = sqlite3_step(stmt.get());
    if (rc != SQLITE_ROW) {
        throw_sqlite_error(db_.get(), "PRAGMA journal_mode");
    }
    const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 0));
    return text != nullptr ? std::string(text) : std::string{};
}

std::size_t EventStore::insert_batch(std::span<const StoredEvent> events) {
    if (events.empty()) {
        return 0U;
    }

    exec_sql(db_.get(), "BEGIN IMMEDIATE;");
    try {
        auto stmt = prepare_stmt(
            db_.get(),
            "INSERT OR IGNORE INTO events "
            "(id, type, author_id, community_id, parent_id, t_client, t_relay, raw_cbor) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?);");

        std::size_t inserted = 0U;
        for (const auto& ev : events) {
            sqlite3_reset(stmt.get());
            sqlite3_clear_bindings(stmt.get());

            bind_hash32(db_.get(), stmt.get(), 1, ev.id);
            if (sqlite3_bind_int64(
                    stmt.get(),
                    2,
                    static_cast<sqlite3_int64>(ev.type)) != SQLITE_OK) {
                throw_sqlite_error(db_.get(), "sqlite3_bind_int64(type)");
            }
            bind_hash32(db_.get(), stmt.get(), 3, ev.author_id);
            bind_optional_hash32(db_.get(), stmt.get(), 4, ev.community_id);
            bind_optional_hash32(db_.get(), stmt.get(), 5, ev.parent_id);
            if (sqlite3_bind_int64(stmt.get(), 6, to_sqlite_u64(ev.t_client)) != SQLITE_OK) {
                throw_sqlite_error(db_.get(), "sqlite3_bind_int64(t_client)");
            }
            if (sqlite3_bind_int64(stmt.get(), 7, to_sqlite_u64(ev.t_relay)) != SQLITE_OK) {
                throw_sqlite_error(db_.get(), "sqlite3_bind_int64(t_relay)");
            }

            if (ev.raw_cbor.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
                throw std::overflow_error("raw_cbor exceeds SQLite BLOB limit");
            }
            const void* blob_ptr =
                ev.raw_cbor.empty() ? static_cast<const void*>("") : ev.raw_cbor.data();
            if (sqlite3_bind_blob(
                    stmt.get(),
                    8,
                    blob_ptr,
                    static_cast<int>(ev.raw_cbor.size()),
                    SQLITE_TRANSIENT) != SQLITE_OK) {
                throw_sqlite_error(db_.get(), "sqlite3_bind_blob(raw_cbor)");
            }

            if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
                throw_sqlite_error(db_.get(), "sqlite3_step(insert)");
            }
            inserted += static_cast<std::size_t>(sqlite3_changes(db_.get()));
        }

        exec_sql(db_.get(), "COMMIT;");
        return inserted;
    } catch (...) {
        sqlite3_exec(db_.get(), "ROLLBACK;", nullptr, nullptr, nullptr);
        throw;
    }
}

std::optional<StoredEvent> EventStore::get_by_id(const protocol_core::Hash32& id) const {
    auto stmt = prepare_stmt(
        db_.get(),
        "SELECT id, type, author_id, community_id, parent_id, t_client, t_relay, raw_cbor "
        "FROM events WHERE id = ?;");
    bind_hash32(db_.get(), stmt.get(), 1, id);

    const int rc = sqlite3_step(stmt.get());
    if (rc == SQLITE_ROW) {
        return read_event_row(stmt.get());
    }
    if (rc == SQLITE_DONE) {
        return std::nullopt;
    }
    throw_sqlite_error(db_.get(), "sqlite3_step(get_by_id)");
}

std::vector<StoredEvent> EventStore::query_community_feed(
    const protocol_core::Hash32& community_id,
    std::uint64_t since_t_relay,
    std::size_t limit) const {
    auto stmt = prepare_stmt(
        db_.get(),
        "SELECT id, type, author_id, community_id, parent_id, t_client, t_relay, raw_cbor "
        "FROM events WHERE community_id = ? AND t_relay >= ? "
        "ORDER BY t_relay DESC, id ASC LIMIT ?;");
    bind_hash32(db_.get(), stmt.get(), 1, community_id);
    if (sqlite3_bind_int64(stmt.get(), 2, to_sqlite_u64(since_t_relay)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(since_t_relay)");
    }
    if (sqlite3_bind_int64(stmt.get(), 3, to_sqlite_limit(limit)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(limit)");
    }
    return collect_rows(db_.get(), stmt.get());
}

std::vector<StoredEvent> EventStore::query_thread_children(
    const protocol_core::Hash32& parent_id,
    std::size_t limit) const {
    auto stmt = prepare_stmt(
        db_.get(),
        "SELECT id, type, author_id, community_id, parent_id, t_client, t_relay, raw_cbor "
        "FROM events WHERE parent_id = ? "
        "ORDER BY t_relay ASC LIMIT ?;");
    bind_hash32(db_.get(), stmt.get(), 1, parent_id);
    if (sqlite3_bind_int64(stmt.get(), 2, to_sqlite_limit(limit)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(limit)");
    }
    return collect_rows(db_.get(), stmt.get());
}

std::vector<StoredEvent> EventStore::query_by_author_type(
    const protocol_core::Hash32& author_id,
    protocol_core::EventType type,
    std::size_t limit) const {
    auto stmt = prepare_stmt(
        db_.get(),
        "SELECT id, type, author_id, community_id, parent_id, t_client, t_relay, raw_cbor "
        "FROM events WHERE author_id = ? AND type = ? "
        "ORDER BY t_relay DESC LIMIT ?;");
    bind_hash32(db_.get(), stmt.get(), 1, author_id);
    if (sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(type)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(type)");
    }
    if (sqlite3_bind_int64(stmt.get(), 3, to_sqlite_limit(limit)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(limit)");
    }
    return collect_rows(db_.get(), stmt.get());
}

std::vector<StoredEvent> EventStore::query_by_type(
    protocol_core::EventType type,
    std::size_t limit) const {
    auto stmt = prepare_stmt(
        db_.get(),
        "SELECT id, type, author_id, community_id, parent_id, t_client, t_relay, raw_cbor "
        "FROM events WHERE type = ? "
        "ORDER BY t_relay ASC, id ASC LIMIT ?;");
    if (sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(type)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(type)");
    }
    if (sqlite3_bind_int64(stmt.get(), 2, to_sqlite_limit(limit)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(limit)");
    }
    return collect_rows(db_.get(), stmt.get());
}

std::vector<StoredEvent> EventStore::query_filter(
    const protocol_core::SubscriptionFilter& filter) const {
    std::string sql =
        "SELECT id, type, author_id, community_id, parent_id, t_client, t_relay, raw_cbor "
        "FROM events WHERE 1=1";
    if (filter.community_id.has_value()) {
        sql += " AND community_id = ?";
    }
    if (filter.parent_id.has_value()) {
        sql += " AND parent_id = ?";
    }
    if (filter.author_id.has_value()) {
        sql += " AND author_id = ?";
    }
    if (filter.since.has_value()) {
        sql += " AND t_relay >= ?";
    }
    if (filter.type.has_value()) {
        sql += " AND type = ?";
    }
    sql += " ORDER BY t_relay ASC, id ASC LIMIT ?;";

    auto stmt = prepare_stmt(db_.get(), sql.c_str());
    int col = 1;
    if (filter.community_id.has_value()) {
        bind_hash32(db_.get(), stmt.get(), col++, *filter.community_id);
    }
    if (filter.parent_id.has_value()) {
        bind_hash32(db_.get(), stmt.get(), col++, *filter.parent_id);
    }
    if (filter.author_id.has_value()) {
        bind_hash32(db_.get(), stmt.get(), col++, *filter.author_id);
    }
    if (filter.since.has_value()) {
        if (sqlite3_bind_int64(stmt.get(), col++, to_sqlite_u64(*filter.since)) != SQLITE_OK) {
            throw_sqlite_error(db_.get(), "sqlite3_bind_int64(since)");
        }
    }
    if (filter.type.has_value()) {
        if (sqlite3_bind_int64(stmt.get(), col++, static_cast<sqlite3_int64>(*filter.type)) !=
            SQLITE_OK) {
            throw_sqlite_error(db_.get(), "sqlite3_bind_int64(type)");
        }
    }
    const std::size_t limit = static_cast<std::size_t>(filter.limit.value_or(500ULL));
    if (sqlite3_bind_int64(stmt.get(), col, to_sqlite_limit(limit)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(limit)");
    }
    return collect_rows(db_.get(), stmt.get());
}

std::size_t EventStore::prune_expired(
    std::uint64_t cutoff_t_relay,
    std::span<const protocol_core::Hash32> sponsored_communities) {
    std::string sql =
        "DELETE FROM events WHERE t_relay < ? AND type NOT IN (7, 8, 9, 10)";
    if (!sponsored_communities.empty()) {
        sql += " AND (community_id IS NULL OR community_id NOT IN (";
        for (std::size_t i = 0; i < sponsored_communities.size(); ++i) {
            if (i > 0U) {
                sql += ", ";
            }
            sql += "?";
        }
        sql += "))";
    }
    sql += ";";

    auto stmt = prepare_stmt(db_.get(), sql.c_str());
    if (sqlite3_bind_int64(stmt.get(), 1, to_sqlite_u64(cutoff_t_relay)) != SQLITE_OK) {
        throw_sqlite_error(db_.get(), "sqlite3_bind_int64(cutoff)");
    }

    int col = 2;
    for (const auto& cid : sponsored_communities) {
        bind_hash32(db_.get(), stmt.get(), col++, cid);
    }

    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        throw_sqlite_error(db_.get(), "sqlite3_step(prune)");
    }
    return static_cast<std::size_t>(sqlite3_changes(db_.get()));
}

}  // namespace redoit::relay::storage
