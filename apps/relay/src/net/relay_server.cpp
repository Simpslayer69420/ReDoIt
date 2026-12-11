#include "net/relay_server.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <future>
#include <stdexcept>
#include <unordered_map>

#include "protocol_core/cbor.hpp"
#include "protocol_core/hash.hpp"
#include "sync/websocket.hpp"

namespace redoit::relay::net {

namespace {

[[nodiscard]] std::uint64_t unix_now_seconds() noexcept {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(now).count());
}

void set_nonblocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        throw std::runtime_error(std::string("fcntl(O_NONBLOCK) failed: ") + std::strerror(errno));
    }
    const int fd_flags = ::fcntl(fd, F_GETFD, 0);
    if (fd_flags >= 0) {
        ::fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC);
    }
}

[[nodiscard]] int create_listening_socket(
    const std::string& host,
    std::uint16_t port,
    std::uint16_t& out_bound_port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    addrinfo* results = nullptr;
    const std::string port_str = std::to_string(port);
    const int gai = ::getaddrinfo(
        host.empty() ? nullptr : host.c_str(),
        port_str.c_str(),
        &hints,
        &results);
    if (gai != 0) {
        throw std::runtime_error(std::string("getaddrinfo failed: ") + gai_strerror(gai));
    }

    int listen_fd = -1;
    for (addrinfo* rp = results; rp != nullptr; rp = rp->ai_next) {
        const int fd = ::socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) {
            continue;
        }
        const int reuse = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        if (::bind(fd, rp->ai_addr, rp->ai_addrlen) == 0 && ::listen(fd, 128) == 0) {
            listen_fd = fd;
            break;
        }
        ::close(fd);
    }
    ::freeaddrinfo(results);

    if (listen_fd < 0) {
        throw std::runtime_error("Failed to bind/listen on " + host + ":" + port_str);
    }

    set_nonblocking(listen_fd);

    sockaddr_storage bound_addr{};
    socklen_t addr_len = sizeof(bound_addr);
    if (::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&bound_addr), &addr_len) != 0) {
        ::close(listen_fd);
        throw std::runtime_error("getsockname failed");
    }

    if (bound_addr.ss_family == AF_INET) {
        const auto* addr4 = reinterpret_cast<const sockaddr_in*>(&bound_addr);
        out_bound_port = ntohs(addr4->sin_port);
    } else if (bound_addr.ss_family == AF_INET6) {
        const auto* addr6 = reinterpret_cast<const sockaddr_in6*>(&bound_addr);
        out_bound_port = ntohs(addr6->sin6_port);
    } else {
        out_bound_port = port;
    }

    return listen_fd;
}

[[nodiscard]] std::string format_peer_ip(const sockaddr_storage& addr) {
    char buf[INET6_ADDRSTRLEN]{};
    if (addr.ss_family == AF_INET) {
        const auto* addr4 = reinterpret_cast<const sockaddr_in*>(&addr);
        if (::inet_ntop(AF_INET, &addr4->sin_addr, buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    } else if (addr.ss_family == AF_INET6) {
        const auto* addr6 = reinterpret_cast<const sockaddr_in6*>(&addr);
        if (::inet_ntop(AF_INET6, &addr6->sin6_addr, buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    }
    return "unknown";
}

struct TokenBucket {
    double tokens = 0.0;
    std::chrono::steady_clock::time_point last_refill = std::chrono::steady_clock::now();

    bool consume(double rate_per_sec, double burst) {
        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - last_refill).count();
        tokens = std::min(burst, tokens + elapsed * rate_per_sec);
        last_refill = now;
        if (tokens < 1.0) {
            return false;
        }
        tokens -= 1.0;
        return true;
    }
};

struct ClientConnection {
    std::uint64_t id = 0;
    int fd = -1;
    std::string peer_ip{};
    bool upgraded = false;
    bool closing = false;
    std::string handshake_buf{};
    std::vector<std::byte> rx_buf{};
    std::vector<std::byte> tx_buf{};
    std::map<std::string, protocol_core::SubscriptionFilter> subscriptions{};
};

[[nodiscard]] bool matches_filter(
    const storage::StoredEvent& ev,
    const protocol_core::SubscriptionFilter& f) noexcept {
    if (f.community_id.has_value() && ev.community_id != f.community_id) {
        return false;
    }
    if (f.parent_id.has_value() && ev.parent_id != f.parent_id) {
        return false;
    }
    if (f.author_id.has_value() && ev.author_id != *f.author_id) {
        return false;
    }
    if (f.since.has_value() && ev.t_relay < *f.since) {
        return false;
    }
    if (f.type.has_value() && ev.type != *f.type) {
        return false;
    }
    return true;
}

[[nodiscard]] std::vector<std::byte> encode_wire_ws_frame(
    const protocol_core::WireMessage& msg) {
    const auto cbor = protocol_core::encode_wire_message(msg);
    return sync::encode_ws_frame(sync::WsOpcode::Binary, cbor, false);
}

}  // namespace

RelayServer::RelayServer(RelayConfig config)
    : config_(std::move(config)),
      verifier_(config_.verifier_config) {}

RelayServer::~RelayServer() {
    stop();
}

void RelayServer::start() {
    if (running_.load(std::memory_order_acquire)) {
        return;
    }

    if (::pipe(wakeup_pipe_) != 0) {
        throw std::runtime_error(std::string("pipe failed: ") + std::strerror(errno));
    }
    try {
        set_nonblocking(wakeup_pipe_[0]);
        set_nonblocking(wakeup_pipe_[1]);
        listen_fd_ = create_listening_socket(config_.bind_host, config_.port, bound_port_);
    } catch (...) {
        close_fds();
        throw;
    }

    running_.store(true, std::memory_order_release);

    try {
        std::promise<void> storage_ready;
        auto storage_future = storage_ready.get_future();
        storage_thread_ = std::thread(&RelayServer::storage_loop, this, &storage_ready);
        storage_future.get();

        const std::uint32_t workers = std::max(1U, config_.worker_threads);
        worker_threads_.reserve(workers);
        for (std::uint32_t i = 0; i < workers; ++i) {
            worker_threads_.emplace_back(&RelayServer::worker_loop, this);
        }

        io_thread_ = std::thread(&RelayServer::io_loop, this);
    } catch (...) {
        stop();
        throw;
    }
}

void RelayServer::stop() noexcept {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        close_fds();
        return;
    }

    verify_cv_.notify_all();
    storage_cv_.notify_all();
    wake_io();

    if (io_thread_.joinable()) {
        io_thread_.join();
    }
    for (auto& w : worker_threads_) {
        if (w.joinable()) {
            w.join();
        }
    }
    worker_threads_.clear();

    if (storage_thread_.joinable()) {
        storage_thread_.join();
    }

    close_fds();
}

void RelayServer::close_fds() noexcept {
    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (wakeup_pipe_[0] >= 0) {
        ::close(wakeup_pipe_[0]);
        wakeup_pipe_[0] = -1;
    }
    if (wakeup_pipe_[1] >= 0) {
        ::close(wakeup_pipe_[1]);
        wakeup_pipe_[1] = -1;
    }
}

void RelayServer::wake_io() noexcept {
    if (wakeup_pipe_[1] >= 0) {
        const std::uint8_t byte = 1U;
        const ssize_t rc = ::write(wakeup_pipe_[1], &byte, 1U);
        (void)rc;
    }
}

void RelayServer::enqueue_outbound(OutboundAction action) {
    {
        std::lock_guard lock(outbound_mutex_);
        outbound_queue_.push_back(std::move(action));
    }
    wake_io();
}

void RelayServer::io_loop() {
    std::unordered_map<std::uint64_t, ClientConnection> conns;
    std::unordered_map<std::string, TokenBucket> rate_buckets;
    std::uint64_t next_conn_id = 1ULL;

    auto queue_tx = [](ClientConnection& conn, std::span<const std::byte> bytes) {
        conn.tx_buf.insert(conn.tx_buf.end(), bytes.begin(), bytes.end());
    };

    while (running_.load(std::memory_order_acquire)) {
        std::vector<pollfd> pfds;
        std::vector<std::uint64_t> pfd_conn_ids;
        pfds.reserve(2U + conns.size());
        pfd_conn_ids.reserve(conns.size());

        pfds.push_back(pollfd{.fd = listen_fd_, .events = POLLIN, .revents = 0});
        pfds.push_back(pollfd{.fd = wakeup_pipe_[0], .events = POLLIN, .revents = 0});

        for (const auto& [conn_id, conn] : conns) {
            short events = POLLIN;
            if (!conn.tx_buf.empty()) {
                events = static_cast<short>(events | POLLOUT);
            }
            pfds.push_back(pollfd{.fd = conn.fd, .events = events, .revents = 0});
            pfd_conn_ids.push_back(conn_id);
        }

        const int ready = ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), 100);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        // Drain wakeup pipe and process outbound frames/broadcasts.
        if ((pfds[1].revents & POLLIN) != 0) {
            std::array<std::byte, 256> drain{};
            while (::read(wakeup_pipe_[0], drain.data(), drain.size()) > 0) {
            }

            std::deque<OutboundAction> actions;
            {
                std::lock_guard lock(outbound_mutex_);
                actions.swap(outbound_queue_);
            }

            for (auto& act : actions) {
                if (auto* send_one = std::get_if<SendToConn>(&act)) {
                    const auto it = conns.find(send_one->conn_id);
                    if (it != conns.end() && it->second.upgraded && !it->second.closing) {
                        queue_tx(it->second, send_one->frame_bytes);
                    }
                } else if (auto* bcast = std::get_if<BroadcastEvent>(&act)) {
                    for (auto& [cid, conn] : conns) {
                        (void)cid;
                        if (!conn.upgraded || conn.closing) {
                            continue;
                        }
                        for (const auto& [sub_id, filter] : conn.subscriptions) {
                            if (matches_filter(bcast->stored, filter)) {
                                const auto frame = encode_wire_ws_frame(protocol_core::EventMessage{
                                    .sub_id = sub_id,
                                    .t_relay = bcast->stored.t_relay,
                                    .raw_event_cbor = bcast->stored.raw_cbor,
                                });
                                queue_tx(conn, frame);
                            }
                        }
                    }
                }
            }
        }

        // Accept new connections.
        if ((pfds[0].revents & POLLIN) != 0) {
            while (true) {
                sockaddr_storage peer_addr{};
                socklen_t peer_len = sizeof(peer_addr);
                const int client_fd =
                    ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&peer_addr), &peer_len);
                if (client_fd < 0) {
                    break;
                }
                try {
                    set_nonblocking(client_fd);
                    const std::uint64_t cid = next_conn_id++;
                    conns.emplace(
                        cid,
                        ClientConnection{
                            .id = cid,
                            .fd = client_fd,
                            .peer_ip = format_peer_ip(peer_addr),
                        });
                } catch (...) {
                    ::close(client_fd);
                }
            }
        }

        // Service existing connections.
        std::vector<std::uint64_t> to_close;
        for (std::size_t i = 0; i < pfd_conn_ids.size(); ++i) {
            const std::uint64_t cid = pfd_conn_ids[i];
            const auto revents = pfds[2U + i].revents;
            auto it = conns.find(cid);
            if (it == conns.end()) {
                continue;
            }
            ClientConnection& conn = it->second;

            if ((revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                to_close.push_back(cid);
                continue;
            }

            if ((revents & POLLIN) != 0) {
                std::array<std::byte, 8192> chunk{};
                while (true) {
                    const ssize_t n = ::recv(conn.fd, chunk.data(), chunk.size(), 0);
                    if (n < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            break;
                        }
                        if (errno == EINTR) {
                            continue;
                        }
                        conn.closing = true;
                        break;
                    }
                    if (n == 0) {
                        conn.closing = true;
                        break;
                    }

                    const auto rec = std::span<const std::byte>{chunk.data(), static_cast<std::size_t>(n)};
                    if (!conn.upgraded) {
                        for (const std::byte b : rec) {
                            conn.handshake_buf.push_back(
                                static_cast<char>(std::to_integer<unsigned char>(b)));
                        }
                        if (conn.handshake_buf.size() > 16384U) {
                            conn.closing = true;
                            break;
                        }
                        const std::size_t hdr_end = conn.handshake_buf.find("\r\n\r\n");
                        if (hdr_end != std::string::npos) {
                            const std::size_t hdr_len = hdr_end + 4U;
                            const std::string_view hdr_view(conn.handshake_buf.data(), hdr_len);
                            const auto ws_key = sync::parse_client_upgrade_key(hdr_view);
                            if (!ws_key.has_value()) {
                                const std::string_view bad_req =
                                    "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\n";
                                queue_tx(
                                    conn,
                                    std::as_bytes(std::span{bad_req.data(), bad_req.size()}));
                                conn.closing = true;
                                break;
                            }

                            const std::string resp = sync::build_server_handshake(*ws_key);
                            queue_tx(conn, std::as_bytes(std::span{resp.data(), resp.size()}));
                            conn.upgraded = true;

                            const auto policy_frame = encode_wire_ws_frame(
                                protocol_core::PolicyMessage{.min_pow = verifier_.policy()});
                            queue_tx(conn, policy_frame);

                            if (conn.handshake_buf.size() > hdr_len) {
                                const auto extra = std::as_bytes(std::span{
                                    conn.handshake_buf.data() + hdr_len,
                                    conn.handshake_buf.size() - hdr_len,
                                });
                                conn.rx_buf.insert(conn.rx_buf.end(), extra.begin(), extra.end());
                            }
                            conn.handshake_buf.clear();
                        }
                    } else {
                        conn.rx_buf.insert(conn.rx_buf.end(), rec.begin(), rec.end());
                        if (conn.rx_buf.size() > 262144U) {
                            conn.closing = true;
                            break;
                        }
                    }
                }
            }

            if (conn.upgraded && !conn.closing && !conn.rx_buf.empty()) {
                while (!conn.rx_buf.empty()) {
                    sync::WsFrame frame{};
                    std::size_t consumed = 0;
                    const auto status =
                        sync::try_decode_ws_frame(conn.rx_buf, true, frame, consumed);
                    if (status == sync::FrameParseStatus::Incomplete) {
                        break;
                    }
                    if (status == sync::FrameParseStatus::ProtocolError) {
                        conn.closing = true;
                        break;
                    }
                    conn.rx_buf.erase(
                        conn.rx_buf.begin(),
                        conn.rx_buf.begin() + static_cast<std::ptrdiff_t>(consumed));

                    if (frame.opcode == sync::WsOpcode::Ping) {
                        const auto pong =
                            sync::encode_ws_frame(sync::WsOpcode::Pong, frame.payload, false);
                        queue_tx(conn, pong);
                        continue;
                    }
                    if (frame.opcode == sync::WsOpcode::Pong) {
                        continue;
                    }
                    if (frame.opcode == sync::WsOpcode::Close) {
                        const auto close_frame =
                            sync::encode_ws_frame(sync::WsOpcode::Close, {}, false);
                        queue_tx(conn, close_frame);
                        conn.closing = true;
                        break;
                    }
                    if (frame.opcode != sync::WsOpcode::Binary) {
                        continue;
                    }

                    const auto wire = protocol_core::decode_wire_message(frame.payload);
                    if (!wire.has_value()) {
                        continue;
                    }

                    if (const auto* pub = std::get_if<protocol_core::PublishMessage>(&*wire)) {
                        auto [bit, inserted] = rate_buckets.try_emplace(
                            conn.peer_ip,
                            TokenBucket{.tokens = config_.rate_limit_burst});
                        (void)inserted;
                        const bool allowed = bit->second.consume(
                            config_.rate_limit_per_sec,
                            config_.rate_limit_burst);
                        if (!allowed) {
                            protocol_core::Hash32 ev_id{};
                            const auto dec = protocol_core::decode_event_signed(pub->raw_event_cbor);
                            if (dec.ok()) {
                                ev_id = protocol_core::compute_event_id(dec.value());
                            }
                            const auto ack_frame = encode_wire_ws_frame(protocol_core::AckMessage{
                                .event_id = ev_id,
                                .accepted = false,
                                .reason = "rate_limited",
                            });
                            queue_tx(conn, ack_frame);
                            continue;
                        }

                        {
                            std::lock_guard lock(verify_mutex_);
                            verify_queue_.push_back(PublishJob{
                                .conn_id = conn.id,
                                .raw_event_cbor = pub->raw_event_cbor,
                                .t_relay = unix_now_seconds(),
                            });
                        }
                        verify_cv_.notify_one();
                    } else if (const auto* sub = std::get_if<protocol_core::SubscribeMessage>(&*wire)) {
                        conn.subscriptions[sub->sub_id] = sub->filter;
                        {
                            std::lock_guard lock(storage_mutex_);
                            storage_queue_.push_back(BackfillJob{
                                .conn_id = conn.id,
                                .sub_id = sub->sub_id,
                                .filter = sub->filter,
                            });
                        }
                        storage_cv_.notify_one();
                    } else if (
                        const auto* unsub = std::get_if<protocol_core::UnsubscribeMessage>(&*wire)) {
                        conn.subscriptions.erase(unsub->sub_id);
                    }
                }
            }

            if (!conn.tx_buf.empty()) {
                std::size_t sent_total = 0;
                while (sent_total < conn.tx_buf.size()) {
                    const auto rem = std::span<const std::byte>{conn.tx_buf}.subspan(sent_total);
                    const ssize_t n = ::send(conn.fd, rem.data(), rem.size(), MSG_NOSIGNAL);
                    if (n < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            break;
                        }
                        if (errno == EINTR) {
                            continue;
                        }
                        conn.closing = true;
                        break;
                    }
                    if (n == 0) {
                        break;
                    }
                    sent_total += static_cast<std::size_t>(n);
                }
                if (sent_total > 0U) {
                    conn.tx_buf.erase(
                        conn.tx_buf.begin(),
                        conn.tx_buf.begin() + static_cast<std::ptrdiff_t>(sent_total));
                }
            }

            if (conn.closing && conn.tx_buf.empty()) {
                to_close.push_back(cid);
            }
        }

        for (const std::uint64_t cid : to_close) {
            const auto it = conns.find(cid);
            if (it != conns.end()) {
                ::close(it->second.fd);
                conns.erase(it);
            }
        }
    }

    for (auto& [cid, conn] : conns) {
        (void)cid;
        ::close(conn.fd);
    }
}

void RelayServer::worker_loop() {
    while (true) {
        PublishJob job{};
        {
            std::unique_lock lock(verify_mutex_);
            verify_cv_.wait(lock, [this]() {
                return !verify_queue_.empty() || !running_.load(std::memory_order_acquire);
            });
            if (verify_queue_.empty() && !running_.load(std::memory_order_acquire)) {
                return;
            }
            job = std::move(verify_queue_.front());
            verify_queue_.pop_front();
        }

        auto res = verifier_.verify(job.raw_event_cbor, job.t_relay);
        if (!res.accepted) {
            enqueue_outbound(SendToConn{
                .conn_id = job.conn_id,
                .frame_bytes = encode_wire_ws_frame(protocol_core::AckMessage{
                    .event_id = res.event_id,
                    .accepted = false,
                    .reason = std::move(res.reason),
                }),
            });
            continue;
        }

        {
            std::lock_guard lock(storage_mutex_);
            storage_queue_.push_back(CommitJob{
                .conn_id = job.conn_id,
                .stored = std::move(res.stored),
            });
        }
        storage_cv_.notify_one();
    }
}

void RelayServer::storage_loop(std::promise<void>* ready_promise) {
    std::optional<storage::EventStore> store;
    try {
        store.emplace(storage::EventStore::open(config_.db_path));
        verifier_.hydrate_from_store(*store);
        ready_promise->set_value();
    } catch (...) {
        ready_promise->set_exception(std::current_exception());
        return;
    }

    const auto flush_interval = std::chrono::milliseconds(std::max(1U, config_.batch_flush_ms));

    while (true) {
        std::deque<StorageJob> batch;
        {
            std::unique_lock lock(storage_mutex_);
            storage_cv_.wait_for(lock, flush_interval, [this]() {
                return !storage_queue_.empty() || !running_.load(std::memory_order_acquire);
            });
            if (storage_queue_.empty() && !running_.load(std::memory_order_acquire)) {
                return;
            }
            batch.swap(storage_queue_);
        }

        std::vector<CommitJob> commits;
        std::vector<BackfillJob> backfills;
        for (auto& item : batch) {
            if (auto* c = std::get_if<CommitJob>(&item)) {
                commits.push_back(std::move(*c));
            } else if (auto* b = std::get_if<BackfillJob>(&item)) {
                backfills.push_back(std::move(*b));
            }
        }

        if (!commits.empty()) {
            std::vector<storage::StoredEvent> to_insert;
            to_insert.reserve(commits.size());
            for (const auto& c : commits) {
                to_insert.push_back(c.stored);
            }
            (void)store->insert_batch(to_insert);

            for (auto& c : commits) {
                enqueue_outbound(SendToConn{
                    .conn_id = c.conn_id,
                    .frame_bytes = encode_wire_ws_frame(protocol_core::AckMessage{
                        .event_id = c.stored.id,
                        .accepted = true,
                        .reason = "ok",
                    }),
                });
                enqueue_outbound(BroadcastEvent{.stored = std::move(c.stored)});
            }
        }

        for (const auto& b : backfills) {
            const auto rows = store->query_filter(b.filter);
            for (const auto& row : rows) {
                enqueue_outbound(SendToConn{
                    .conn_id = b.conn_id,
                    .frame_bytes = encode_wire_ws_frame(protocol_core::EventMessage{
                        .sub_id = b.sub_id,
                        .t_relay = row.t_relay,
                        .raw_event_cbor = row.raw_cbor,
                    }),
                });
            }
            enqueue_outbound(SendToConn{
                .conn_id = b.conn_id,
                .frame_bytes = encode_wire_ws_frame(protocol_core::EoseMessage{.sub_id = b.sub_id}),
            });
        }
    }
}

}  // namespace redoit::relay::net
