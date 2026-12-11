#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "protocol_core/event.hpp"
#include "protocol_core/types.hpp"

namespace redoit::protocol_core {

using PublicKey = std::array<std::byte, 32>;
using PrivateKey = std::array<std::byte, 32>;
using Signature64 = std::array<std::byte, 64>;

struct KeyPair {
    PublicKey public_key{};
    PrivateKey private_key{};

    bool operator==(const KeyPair&) const = default;
};

struct Identity {
    KeyPair master;
    KeyPair subkey;

    bool operator==(const Identity&) const = default;
};

/**
 * Generates a fresh Ed25519 keypair using OpenSSL.
 */
[[nodiscard]] KeyPair generate_keypair();

/**
 * Generates a fresh Master + Subkey Ed25519 identity pair.
 */
[[nodiscard]] Identity generate_identity();

/**
 * Computes SHA-256(pubkey) as author_id or subkey_fp.
 */
[[nodiscard]] Hash32 key_id(const PublicKey& pubkey);

/**
 * Signs message bytes using an Ed25519 private key.
 */
[[nodiscard]] Signature64 sign_bytes(
    const PrivateKey& privkey,
    std::span<const std::byte> message);

/**
 * Verifies a 64-byte Ed25519 signature over message bytes.
 */
[[nodiscard]] bool verify_bytes(
    const PublicKey& pubkey,
    std::span<const std::byte> message,
    std::span<const std::byte> signature);

/**
 * Computes ID(event) = SHA-256(encode_event_unsigned(event)) and sets event.signature.
 */
void sign_event(Event& event, const PrivateKey& subkey_priv);

/**
 * Verifies event.signature against compute_event_id(event) using subkey_pub.
 */
[[nodiscard]] bool verify_event_signature(const Event& event, const PublicKey& subkey_pub);

/**
 * Computes the domain-separated digest signed by Master Key for subkey delegation.
 */
[[nodiscard]] Hash32 delegation_signing_digest(
    const PublicKey& master_pub,
    const PublicKey& subkey_pub,
    std::uint64_t expires_at);

/**
 * Computes the domain-separated digest signed by Master Key for subkey revocation.
 */
[[nodiscard]] Hash32 revocation_signing_digest(
    const PublicKey& master_pub,
    const Hash32& revoked_subkey_fp);

/**
 * Serializes an Identity to a compact 132-byte binary format ("RDI1" + keys).
 */
[[nodiscard]] std::vector<std::byte> serialize_identity(const Identity& id);

/**
 * Deserializes an Identity from raw bytes, returning std::nullopt on malformed input.
 */
[[nodiscard]] std::optional<Identity> deserialize_identity(std::span<const std::byte> bytes);

}  // namespace redoit::protocol_core
