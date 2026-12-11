#include "sync/relay_client.hpp"

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <string>

#include "protocol_core/cbor.hpp"
#include "protocol_core/hash.hpp"
#include "sync/websocket.hpp"

namespace redoit::sync {

namespace {

void set_socket_timeout(int fd, std::uint32_t timeout_ms) {
    timeval tv{};
    tv.tv_sec = static_cast<time_t>(timeout_ms / 1000U);
    tv.tv_usec = static_cast<suseconds_t>((timeout_ms % 1000U) * 1000U);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

void send_all(int fd, std::span<const std::byte> data) {
    std::size_t sent = 0;
    while (sent < data.size()) {
        const auto chunk = data.subspan(sent);
        const ssize_t n = ::send(fd, chunk.data(), chunk.size(), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error(std::string("Socket send failed: ") + std::strerror(errno));
        }
        if (n == 0) {
            throw std::runtime_error("Socket closed during send");
        }
        sent += static_cast<std::size_t>(n);
    }
}

[[nodiscard]] int connect_tcp(
    const std::string& host,
    std::uint16_t port,
    std::uint32_t timeout_ms) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* results = nullptr;
    const std::string port_str = std::to_string(port);
    const int gai = ::getaddrinfo(host.c_str(), port_str.c_str(), &hints, &results);
    if (gai != 0) {
        throw std::runtime_error(
            std::string("Failed to resolve relay host: ") + gai_strerror(gai));
    }

    int connected_fd = -1;
    for (addrinfo* rp = results; rp != nullptr; rp = rp->ai_next) {
        const int fd = ::socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) {
            continue;
        }
        set_socket_timeout(fd, timeout_ms);
        if (::connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) {
            connected_fd = fd;
            break;
        }
        ::close(fd);
    }
    ::freeaddrinfo(results);

    if (connected_fd < 0) {
        throw std::runtime_error("Failed to connect to relay " + host + ":" + port_str);
    }
    return connected_fd;
}

}  // namespace

RelayClient::RelayClient(int fd) noexcept : fd_(fd) {}

RelayClient::~RelayClient() {
    close();
}

RelayClient::RelayClient(RelayClient&& other) noexcept
    : fd_(other.fd_),
      next_sub_seq_(other.next_sub_seq_),
      rx_buffer_(std::move(other.rx_buffer_)),
      policy_(std::move(other.policy_)) {
    other.fd_ = -1;
}

RelayClient& RelayClient::operator=(RelayClient&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = other.fd_;
        next_sub_seq_ = other.next_sub_seq_;
        rx_buffer_ = std::move(other.rx_buffer_);
        policy_ = std::move(other.policy_);
        other.fd_ = -1;
    }
    return *this;
}

void RelayClient::close() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

RelayClient RelayClient::connect(
    const std::string& host,
    std::uint16_t port,
    std::uint32_t timeout_ms) {
    RelayClient client(connect_tcp(host, port, timeout_ms));

    std::string ws_key;
    const std::string host_header = host + ":" + std::to_string(port);
    const std::string req = build_client_handshake(host_header, "/", ws_key);
    send_all(client.fd_, std::as_bytes(std::span{req.data(), req.size()}));

    std::string header_buf;
    std::array<std::byte, 4096> chunk{};
    while (true) {
        const ssize_t n = ::recv(client.fd_, chunk.data(), chunk.size(), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error(
                std::string("Handshake recv failed: ") + std::strerror(errno));
        }
        if (n == 0) {
            throw std::runtime_error("Relay closed connection during WebSocket handshake");
        }

        const auto received = std::span<const std::byte>{chunk.data(), static_cast<std::size_t>(n)};
        for (const std::byte b : received) {
            header_buf.push_back(static_cast<char>(std::to_integer<unsigned char>(b)));
        }

        const std::size_t end_pos = header_buf.find("\r\n\r\n");
        if (end_pos != std::string::npos) {
            const std::size_t hdr_len = end_pos + 4U;
            const std::string_view hdr_view(header_buf.data(), hdr_len);
            if (!verify_server_handshake(hdr_view, ws_key)) {
                throw std::runtime_error("Relay failed WebSocket handshake verification");
            }
            if (header_buf.size() > hdr_len) {
                const auto leftover =
                    std::as_bytes(std::span{header_buf.data() + hdr_len, header_buf.size() - hdr_len});
                client.rx_buffer_.insert(
                    client.rx_buffer_.end(),
                    leftover.begin(),
                    leftover.end());
            }
            break;
        }
        if (header_buf.size() > 16384U) {
            throw std::runtime_error("HTTP handshake response too large");
        }
    }

    const auto initial = client.read_next_wire_message();
    if (const auto* pol = std::get_if<protocol_core::PolicyMessage>(&initial)) {
        client.policy_ = pol->min_pow;
    } else {
        throw std::runtime_error("Expected initial POLICY message from relay");
    }

    return client;
}

std::uint32_t RelayClient::required_pow(protocol_core::EventType type) const noexcept {
    const auto it = policy_.find(type);
    return it != policy_.end() ? it->second : 0U;
}

void RelayClient::send_frame(
    std::uint8_t opcode_raw,
    std::span<const std::byte> payload) {
    const auto frame = encode_ws_frame(static_cast<WsOpcode>(opcode_raw), payload, true);
    send_all(fd_, frame);
}

void RelayClient::send_wire(const protocol_core::WireMessage& msg) {
    const auto cbor = protocol_core::encode_wire_message(msg);
    send_frame(static_cast<std::uint8_t>(WsOpcode::Binary), cbor);
}

protocol_core::WireMessage RelayClient::read_next_wire_message() {
    while (true) {
        WsFrame frame{};
        std::size_t consumed = 0;
        const FrameParseStatus status =
            try_decode_ws_frame(rx_buffer_, false, frame, consumed);

        if (status == FrameParseStatus::ProtocolError) {
            throw std::runtime_error("WebSocket protocol error from relay");
        }

        if (status == FrameParseStatus::Complete) {
            rx_buffer_.erase(
                rx_buffer_.begin(),
                rx_buffer_.begin() + static_cast<std::ptrdiff_t>(consumed));

            if (frame.opcode == WsOpcode::Ping) {
                send_frame(static_cast<std::uint8_t>(WsOpcode::Pong), frame.payload);
                continue;
            }
            if (frame.opcode == WsOpcode::Pong) {
                continue;
            }
            if (frame.opcode == WsOpcode::Close) {
                throw std::runtime_error("Relay closed WebSocket connection");
            }
            if (frame.opcode != WsOpcode::Binary) {
                throw std::runtime_error("Unexpected non-binary WebSocket frame from relay");
            }

            const auto decoded = protocol_core::decode_wire_message(frame.payload);
            if (!decoded.has_value()) {
                throw std::runtime_error("Malformed CBOR wire message from relay");
            }
            return *decoded;
        }

        std::array<std::byte, 4096> chunk{};
        const ssize_t n = ::recv(fd_, chunk.data(), chunk.size(), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error(std::string("Socket recv failed: ") + std::strerror(errno));
        }
        if (n == 0) {
            throw std::runtime_error("Relay disconnected unexpectedly");
        }
        rx_buffer_.insert(
            rx_buffer_.end(),
            chunk.begin(),
            chunk.begin() + static_cast<std::ptrdiff_t>(n));
    }
}

protocol_core::AckMessage RelayClient::publish(const protocol_core::Event& event) {
    const protocol_core::Hash32 expected_id = protocol_core::compute_event_id(event);
    const auto raw_event = protocol_core::encode_event_signed(event);
    send_wire(protocol_core::PublishMessage{.raw_event_cbor = raw_event});

    while (true) {
        const auto msg = read_next_wire_message();
        if (const auto* ack = std::get_if<protocol_core::AckMessage>(&msg)) {
            if (ack->event_id == expected_id) {
                return *ack;
            }
        }
    }
}

std::vector<ReceivedEvent> RelayClient::fetch(const protocol_core::SubscriptionFilter& filter) {
    const std::string sub_id = "sub-" + std::to_string(next_sub_seq_++);
    send_wire(protocol_core::SubscribeMessage{.sub_id = sub_id, .filter = filter});

    std::vector<ReceivedEvent> out;
    while (true) {
        const auto msg = read_next_wire_message();
        if (const auto* ev_msg = std::get_if<protocol_core::EventMessage>(&msg)) {
            if (ev_msg->sub_id != sub_id) {
                continue;
            }
            const auto decoded = protocol_core::decode_event_signed(ev_msg->raw_event_cbor);
            if (!decoded.ok()) {
                continue;
            }
            out.push_back(ReceivedEvent{
                .t_relay = ev_msg->t_relay,
                .event = decoded.value(),
                .raw_cbor = ev_msg->raw_event_cbor,
            });
        } else if (const auto* eose = std::get_if<protocol_core::EoseMessage>(&msg)) {
            if (eose->sub_id == sub_id) {
                break;
            }
        }
    }

    send_wire(protocol_core::UnsubscribeMessage{.sub_id = sub_id});
    return out;
}

}  // namespace redoit::sync
