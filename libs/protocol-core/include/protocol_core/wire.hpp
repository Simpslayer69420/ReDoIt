#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "protocol_core/types.hpp"

namespace redoit::protocol_core {

enum class WireMessageType : std::uint8_t {
    Publish = 1,
    Subscribe = 2,
    Unsubscribe = 3,
    NegOpen = 4,
    NegMsgClient = 5,
    Ack = 10,
    EventMsg = 11,
    Eose = 12,
    NegMsgRelay = 13,
    Policy = 14,
};

struct SubscriptionFilter {
    std::optional<Hash32> community_id = std::nullopt;
    std::optional<Hash32> parent_id = std::nullopt;
    std::optional<Hash32> author_id = std::nullopt;
    std::optional<std::uint64_t> since = std::nullopt;
    std::optional<std::uint64_t> limit = std::nullopt;
    std::optional<EventType> type = std::nullopt;

    bool operator==(const SubscriptionFilter&) const = default;
};

struct PublishMessage {
    std::vector<std::byte> raw_event_cbor;
    bool operator==(const PublishMessage&) const = default;
};

struct SubscribeMessage {
    std::string sub_id;
    SubscriptionFilter filter;
    bool operator==(const SubscribeMessage&) const = default;
};

struct UnsubscribeMessage {
    std::string sub_id;
    bool operator==(const UnsubscribeMessage&) const = default;
};

struct AckMessage {
    Hash32 event_id{};
    bool accepted = false;
    std::string reason;
    bool operator==(const AckMessage&) const = default;
};

struct EventMessage {
    std::string sub_id;
    std::uint64_t t_relay = 0;
    std::vector<std::byte> raw_event_cbor;
    bool operator==(const EventMessage&) const = default;
};

struct EoseMessage {
    std::string sub_id;
    bool operator==(const EoseMessage&) const = default;
};

struct PolicyMessage {
    std::map<EventType, std::uint32_t> min_pow;
    bool operator==(const PolicyMessage&) const = default;
};

using WireMessage = std::variant<
    PublishMessage,
    SubscribeMessage,
    UnsubscribeMessage,
    AckMessage,
    EventMessage,
    EoseMessage,
    PolicyMessage>;

/**
 * Encodes a WebSocket protocol frame into Deterministic CBOR array format.
 */
[[nodiscard]] std::vector<std::byte> encode_wire_message(const WireMessage& msg);

/**
 * Decodes a WebSocket protocol frame from untrusted binary CBOR bytes.
 */
[[nodiscard]] std::optional<WireMessage> decode_wire_message(
    std::span<const std::byte> frame_bytes);

}  // namespace redoit::protocol_core
