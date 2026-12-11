#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "protocol_core/wire.hpp"
#include "storage/event_store.hpp"
#include "verify/verifier.hpp"

namespace redoit::relay::net {

struct RelayConfig {
    std::string bind_host = "127.0.0.1";
    std::uint16_t port = 8080;
    std::filesystem::path db_path = "relay.db";
    std::uint32_t worker_threads = 2;
    std::uint32_t batch_flush_ms = 15;
    double rate_limit_per_sec = 50.0;
    double rate_limit_burst = 100.0;
    verify::VerifierConfig verifier_config{};
};

/**
 * 3-tier WebSocket relay server matching DESIGN.md Section 3.1:
 *   1. Network I/O Thread (non-blocking poll loop, RFC 6455, per-IP rate limiting, fan-out)
 *   2. Verification Worker Pool (CBOR, PoW, delegation cache, Ed25519 signature checks)
 *   3. Single Storage Writer Thread (batched SQLite WAL transactions + backfill queries)
 */
class RelayServer {
public:
    explicit RelayServer(RelayConfig config = {});
    ~RelayServer();

    RelayServer(const RelayServer&) = delete;
    RelayServer& operator=(const RelayServer&) = delete;
    RelayServer(RelayServer&&) = delete;
    RelayServer& operator=(RelayServer&&) = delete;

    /**
     * Binds the listening socket, opens/hydrates SQLite WAL storage, and starts all threads.
     */
    void start();

    /**
     * Gracefully stops all threads and closes all sockets. Safe to call multiple times.
     */
    void stop() noexcept;

    [[nodiscard]] std::uint16_t bound_port() const noexcept {
        return bound_port_;
    }

    [[nodiscard]] bool is_running() const noexcept {
        return running_.load(std::memory_order_acquire);
    }

private:
    struct PublishJob {
        std::uint64_t conn_id = 0;
        std::vector<std::byte> raw_event_cbor;
        std::uint64_t t_relay = 0;
    };

    struct CommitJob {
        std::uint64_t conn_id = 0;
        storage::StoredEvent stored;
    };

    struct BackfillJob {
        std::uint64_t conn_id = 0;
        std::string sub_id;
        protocol_core::SubscriptionFilter filter;
    };

    using StorageJob = std::variant<CommitJob, BackfillJob>;

    struct SendToConn {
        std::uint64_t conn_id = 0;
        std::vector<std::byte> frame_bytes;
    };

    struct BroadcastEvent {
        storage::StoredEvent stored;
    };

    using OutboundAction = std::variant<SendToConn, BroadcastEvent>;

    void io_loop();
    void worker_loop();
    void storage_loop(std::promise<void>* ready_promise);

    void wake_io() noexcept;
    void enqueue_outbound(OutboundAction action);
    void close_fds() noexcept;

    RelayConfig config_;
    verify::EventVerifier verifier_;

    std::atomic<bool> running_{false};
    std::uint16_t bound_port_ = 0;
    int listen_fd_ = -1;
    int wakeup_pipe_[2]{-1, -1};

    std::mutex verify_mutex_;
    std::condition_variable verify_cv_;
    std::deque<PublishJob> verify_queue_;

    std::mutex storage_mutex_;
    std::condition_variable storage_cv_;
    std::deque<StorageJob> storage_queue_;

    std::mutex outbound_mutex_;
    std::deque<OutboundAction> outbound_queue_;

    std::thread io_thread_;
    std::vector<std::thread> worker_threads_;
    std::thread storage_thread_;
};

}  // namespace redoit::relay::net
