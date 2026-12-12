#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "protocol_core/event.hpp"
#include "protocol_core/types.hpp"
#include "protocol_core/wire.hpp"

namespace redoit::sync {

struct ReceivedEvent {
    std::uint64_t t_relay = 0;
    protocol_core::Event event;
    std::vector<std::byte> raw_cbor;
};

/**
 * Blocking WebSocket client for connecting to a ReDoIt relay,
 * publishing signed events, and subscribing/fetching historical + live events.
 */
class RelayClient {
public:
    ~RelayClient();
    RelayClient(RelayClient&& other) noexcept;
    RelayClient& operator=(RelayClient&& other) noexcept;
    RelayClient(const RelayClient&) = delete;
    RelayClient& operator=(const RelayClient&) = delete;

    /**
     * Connects to host:port over TCP, completes the RFC 6455 WebSocket handshake,
     * and reads the relay's initial POLICY frame.
     */
    [[nodiscard]] static RelayClient connect(
        const std::string& host,
        std::uint16_t port,
        std::uint32_t timeout_ms = 5000U);

    [[nodiscard]] const std::map<protocol_core::EventType, std::uint32_t>& policy() const noexcept {
        return policy_;
    }

    [[nodiscard]] std::uint32_t required_pow(protocol_core::EventType type) const noexcept;

    /**
     * Publishes a signed event and blocks until the relay responds with ACK.
     */
    [[nodiscard]] protocol_core::AckMessage publish(const protocol_core::Event& event);

    /**
     * Subscribes with filter, collects all EVENT messages until EOSE, then unsubscribes.
     */
    [[nodiscard]] std::vector<ReceivedEvent> fetch(
        const protocol_core::SubscriptionFilter& filter);

    void close() noexcept;

private:
    explicit RelayClient(int fd) noexcept;

    void send_frame(
        std::uint8_t opcode_raw,
        std::span<const std::byte> payload);
    void send_wire(const protocol_core::WireMessage& msg);
    [[nodiscard]] protocol_core::WireMessage read_next_wire_message();

    int fd_ = -1;
    std::uint64_t next_sub_seq_ = 1ULL;
    std::vector<std::byte> rx_buffer_;
    std::map<protocol_core::EventType, std::uint32_t> policy_;
};

}  // namespace redoit::sync
