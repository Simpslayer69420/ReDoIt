#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <shared_mutex>
#include <span>
#include <string>
#include <utility>

#include "protocol_core/crypto.hpp"
#include "protocol_core/types.hpp"
#include "storage/event_store.hpp"

namespace redoit::relay::verify {

struct VerifierConfig {
    std::map<protocol_core::EventType, std::uint32_t> min_pow;
    std::uint64_t max_clock_skew_seconds = 600ULL;
};

[[nodiscard]] std::map<protocol_core::EventType, std::uint32_t> make_uniform_pow_policy(
    std::uint32_t bits);

struct VerifyResult {
    bool accepted = false;
    protocol_core::Hash32 event_id{};
    std::string reason;
    storage::StoredEvent stored{};
};

/**
 * Thread-safe event verification pipeline executed by the relay worker pool:
 *   1. Deterministic CBOR decode (max 64 KB)
 *   2. Timestamp bounds check (|t_client - t_relay| <= max_clock_skew_seconds)
 *   3. Constant-time Hashcash PoW check
 *   4. Subkey delegation / revocation check + Ed25519 signature verification
 */
class EventVerifier {
public:
    explicit EventVerifier(VerifierConfig config = {});

    /**
     * Hydrates the in-memory delegation and revocation caches from SQLite on startup.
     */
    void hydrate_from_store(const storage::EventStore& store);

    [[nodiscard]] const std::map<protocol_core::EventType, std::uint32_t>& policy() const noexcept {
        return config_.min_pow;
    }

    [[nodiscard]] std::uint32_t required_pow(protocol_core::EventType type) const noexcept;

    /**
     * Validates raw wire CBOR bytes against protocol rules at ingestion time t_relay.
     */
    [[nodiscard]] VerifyResult verify(
        std::span<const std::byte> raw_event_cbor,
        std::uint64_t t_relay);

private:
    struct DelegatedKey {
        protocol_core::PublicKey subkey_pub{};
        std::uint64_t expires_at = 0;
    };

    using SubkeyKey = std::pair<protocol_core::Hash32, protocol_core::Hash32>;

    VerifierConfig config_;
    mutable std::shared_mutex cache_mutex_;
    std::map<SubkeyKey, DelegatedKey> active_delegations_;
    std::set<SubkeyKey> revoked_keys_;
};

}  // namespace redoit::relay::verify
