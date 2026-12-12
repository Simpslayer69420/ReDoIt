#include "verify/verifier.hpp"

#include <mutex>

#include "protocol_core/cbor.hpp"
#include "protocol_core/hash.hpp"
#include "protocol_core/payload.hpp"
#include "protocol_core/pow.hpp"

namespace redoit::relay::verify {

namespace {

[[nodiscard]] VerifyResult reject(
    const protocol_core::Hash32& id,
    std::string reason) {
    VerifyResult res{};
    res.accepted = false;
    res.event_id = id;
    res.reason = std::move(reason);
    return res;
}

}  // namespace

std::map<protocol_core::EventType, std::uint32_t> make_uniform_pow_policy(
    std::uint32_t bits) {
    std::map<protocol_core::EventType, std::uint32_t> m;
    for (std::uint8_t t = 1; t <= 10; ++t) {
        m[static_cast<protocol_core::EventType>(t)] = bits;
    }
    return m;
}

EventVerifier::EventVerifier(VerifierConfig config) : config_(std::move(config)) {
    if (config_.min_pow.empty()) {
        config_.min_pow = make_uniform_pow_policy(8U);
    }
}

std::uint32_t EventVerifier::required_pow(protocol_core::EventType type) const noexcept {
    const auto it = config_.min_pow.find(type);
    return it != config_.min_pow.end() ? it->second : 0U;
}

void EventVerifier::hydrate_from_store(const storage::EventStore& store) {
    const auto delegations =
        store.query_by_type(protocol_core::EventType::Delegation, 100000U);
    const auto revocations =
        store.query_by_type(protocol_core::EventType::Revocation, 100000U);

    std::unique_lock lock(cache_mutex_);
    active_delegations_.clear();
    revoked_keys_.clear();

    for (const auto& stored : delegations) {
        const auto dec = protocol_core::decode_event_signed(stored.raw_cbor);
        if (!dec.ok()) {
            continue;
        }
        const auto& ev = dec.value();
        const auto payload = protocol_core::decode_delegation_payload(ev.payload);
        if (!payload.has_value()) {
            continue;
        }
        if (protocol_core::key_id(payload->master_pub) != ev.author_id ||
            protocol_core::key_id(payload->subkey_pub) != ev.subkey_fp) {
            continue;
        }
        const auto digest = protocol_core::delegation_signing_digest(
            payload->master_pub,
            payload->subkey_pub,
            payload->expires_at);
        if (!protocol_core::verify_bytes(payload->master_pub, digest, payload->master_sig) ||
            !protocol_core::verify_event_signature(ev, payload->subkey_pub)) {
            continue;
        }
        active_delegations_[{ev.author_id, ev.subkey_fp}] = DelegatedKey{
            .subkey_pub = payload->subkey_pub,
            .expires_at = payload->expires_at,
        };
    }

    for (const auto& stored : revocations) {
        const auto dec = protocol_core::decode_event_signed(stored.raw_cbor);
        if (!dec.ok()) {
            continue;
        }
        const auto& ev = dec.value();
        const auto payload = protocol_core::decode_revocation_payload(ev.payload);
        if (!payload.has_value()) {
            continue;
        }
        if (protocol_core::key_id(payload->master_pub) != ev.author_id) {
            continue;
        }
        const auto digest = protocol_core::revocation_signing_digest(
            payload->master_pub,
            payload->revoked_subkey_fp);
        if (!protocol_core::verify_bytes(payload->master_pub, digest, payload->master_sig)) {
            continue;
        }
        const SubkeyKey revoked_key{ev.author_id, payload->revoked_subkey_fp};
        revoked_keys_.insert(revoked_key);
        active_delegations_.erase(revoked_key);
    }
}

VerifyResult EventVerifier::verify(
    std::span<const std::byte> raw_event_cbor,
    std::uint64_t t_relay) {
    const auto decoded = protocol_core::decode_event_signed(raw_event_cbor);
    if (!decoded.ok()) {
        return reject({}, "invalid_cbor");
    }

    const auto& ev = decoded.value();
    const protocol_core::Hash32 id = protocol_core::compute_event_id(ev);

    const std::uint64_t skew =
        (ev.t_client >= t_relay) ? (ev.t_client - t_relay) : (t_relay - ev.t_client);
    if (skew > config_.max_clock_skew_seconds) {
        return reject(id, "timestamp_out_of_bounds");
    }

    if (!protocol_core::meets_pow_difficulty(id, required_pow(ev.type))) {
        return reject(id, "pow_too_low");
    }

    if (ev.type == protocol_core::EventType::Delegation) {
        const auto payload = protocol_core::decode_delegation_payload(ev.payload);
        if (!payload.has_value()) {
            return reject(id, "invalid_delegation_payload");
        }
        if (protocol_core::key_id(payload->master_pub) != ev.author_id ||
            protocol_core::key_id(payload->subkey_pub) != ev.subkey_fp) {
            return reject(id, "delegation_key_mismatch");
        }
        if (payload->expires_at != 0ULL && payload->expires_at < t_relay) {
            return reject(id, "subkey_expired");
        }
        const auto digest = protocol_core::delegation_signing_digest(
            payload->master_pub,
            payload->subkey_pub,
            payload->expires_at);
        if (!protocol_core::verify_bytes(payload->master_pub, digest, payload->master_sig)) {
            return reject(id, "invalid_delegation_signature");
        }
        if (!protocol_core::verify_event_signature(ev, payload->subkey_pub)) {
            return reject(id, "invalid_signature");
        }

        const SubkeyKey key{ev.author_id, ev.subkey_fp};
        {
            std::unique_lock lock(cache_mutex_);
            if (revoked_keys_.contains(key)) {
                return reject(id, "subkey_revoked");
            }
            active_delegations_[key] = DelegatedKey{
                .subkey_pub = payload->subkey_pub,
                .expires_at = payload->expires_at,
            };
        }
    } else if (ev.type == protocol_core::EventType::Revocation) {
        const auto payload = protocol_core::decode_revocation_payload(ev.payload);
        if (!payload.has_value()) {
            return reject(id, "invalid_revocation_payload");
        }
        if (protocol_core::key_id(payload->master_pub) != ev.author_id) {
            return reject(id, "revocation_key_mismatch");
        }
        const auto digest = protocol_core::revocation_signing_digest(
            payload->master_pub,
            payload->revoked_subkey_fp);
        if (!protocol_core::verify_bytes(payload->master_pub, digest, payload->master_sig)) {
            return reject(id, "invalid_revocation_signature");
        }

        // Allow revocation outer event to be signed either by Master Key or an active subkey.
        protocol_core::PublicKey signer_pub{};
        bool signer_ok = false;
        if (ev.subkey_fp == ev.author_id) {
            signer_pub = payload->master_pub;
            signer_ok = true;
        } else {
            std::shared_lock lock(cache_mutex_);
            const SubkeyKey signer_key{ev.author_id, ev.subkey_fp};
            const auto it = active_delegations_.find(signer_key);
            if (!revoked_keys_.contains(signer_key) && it != active_delegations_.end()) {
                signer_pub = it->second.subkey_pub;
                signer_ok = (it->second.expires_at == 0ULL || it->second.expires_at >= t_relay);
            }
        }
        if (!signer_ok || !protocol_core::verify_event_signature(ev, signer_pub)) {
            return reject(id, "invalid_signature");
        }

        const SubkeyKey revoked_key{ev.author_id, payload->revoked_subkey_fp};
        {
            std::unique_lock lock(cache_mutex_);
            revoked_keys_.insert(revoked_key);
            active_delegations_.erase(revoked_key);
        }
    } else {
        const SubkeyKey key{ev.author_id, ev.subkey_fp};
        DelegatedKey delegated{};
        {
            std::shared_lock lock(cache_mutex_);
            if (revoked_keys_.contains(key)) {
                return reject(id, "subkey_revoked");
            }
            const auto it = active_delegations_.find(key);
            if (it == active_delegations_.end()) {
                return reject(id, "subkey_not_delegated");
            }
            delegated = it->second;
        }
        if (delegated.expires_at != 0ULL && delegated.expires_at < t_relay) {
            return reject(id, "subkey_expired");
        }
        if (!protocol_core::verify_event_signature(ev, delegated.subkey_pub)) {
            return reject(id, "invalid_signature");
        }
    }

    VerifyResult res{};
    res.accepted = true;
    res.event_id = id;
    res.reason = "ok";
    res.stored = storage::StoredEvent{
        .id = id,
        .type = ev.type,
        .author_id = ev.author_id,
        .community_id = ev.community_id,
        .parent_id = ev.parent_id,
        .t_client = ev.t_client,
        .t_relay = t_relay,
        .raw_cbor = std::vector<std::byte>(raw_event_cbor.begin(), raw_event_cbor.end()),
    };
    return res;
}

}  // namespace redoit::relay::verify
