#include "protocol_core/crypto.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <string_view>

#include "protocol_core/hash.hpp"

namespace redoit::protocol_core {

namespace {

struct EvpPkeyDeleter {
    void operator()(EVP_PKEY* pkey) const noexcept {
        EVP_PKEY_free(pkey);
    }
};

struct EvpPkeyCtxDeleter {
    void operator()(EVP_PKEY_CTX* ctx) const noexcept {
        EVP_PKEY_CTX_free(ctx);
    }
};

struct EvpMdCtxDeleter {
    void operator()(EVP_MD_CTX* ctx) const noexcept {
        EVP_MD_CTX_free(ctx);
    }
};

using UniquePkey = std::unique_ptr<EVP_PKEY, EvpPkeyDeleter>;
using UniquePkeyCtx = std::unique_ptr<EVP_PKEY_CTX, EvpPkeyCtxDeleter>;
using UniqueMdCtx = std::unique_ptr<EVP_MD_CTX, EvpMdCtxDeleter>;

constexpr std::array<std::byte, 4> kIdentityMagic{
    std::byte{'R'}, std::byte{'D'}, std::byte{'I'}, std::byte{'1'}};

void append_bytes(std::vector<std::byte>& out, std::string_view text) {
    for (const char ch : text) {
        out.push_back(static_cast<std::byte>(static_cast<unsigned char>(ch)));
    }
}

void append_span(std::vector<std::byte>& out, std::span<const std::byte> data) {
    out.insert(out.end(), data.begin(), data.end());
}

void append_be_u64(std::vector<std::byte>& out, std::uint64_t val) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::byte>(
            static_cast<std::uint8_t>((val >> static_cast<unsigned>(shift)) & 0xFFULL)));
    }
}

}  // namespace

KeyPair generate_keypair() {
    UniquePkeyCtx kctx(EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr));
    if (!kctx || EVP_PKEY_keygen_init(kctx.get()) != 1) {
        throw std::runtime_error("EVP_PKEY_keygen_init(ED25519) failed");
    }

    EVP_PKEY* raw_pkey = nullptr;
    if (EVP_PKEY_keygen(kctx.get(), &raw_pkey) != 1 || raw_pkey == nullptr) {
        throw std::runtime_error("EVP_PKEY_keygen(ED25519) failed");
    }
    UniquePkey pkey(raw_pkey);

    KeyPair kp{};
    std::size_t pub_len = kp.public_key.size();
    std::size_t priv_len = kp.private_key.size();

    if (EVP_PKEY_get_raw_public_key(
            pkey.get(),
            reinterpret_cast<unsigned char*>(kp.public_key.data()),
            &pub_len) != 1 ||
        pub_len != kp.public_key.size()) {
        throw std::runtime_error("EVP_PKEY_get_raw_public_key failed");
    }

    if (EVP_PKEY_get_raw_private_key(
            pkey.get(),
            reinterpret_cast<unsigned char*>(kp.private_key.data()),
            &priv_len) != 1 ||
        priv_len != kp.private_key.size()) {
        throw std::runtime_error("EVP_PKEY_get_raw_private_key failed");
    }

    return kp;
}

Identity generate_identity() {
    return Identity{
        .master = generate_keypair(),
        .subkey = generate_keypair(),
    };
}

Hash32 key_id(const PublicKey& pubkey) {
    return sha256(pubkey);
}

Signature64 sign_bytes(const PrivateKey& privkey, std::span<const std::byte> message) {
    UniquePkey pkey(EVP_PKEY_new_raw_private_key(
        EVP_PKEY_ED25519,
        nullptr,
        reinterpret_cast<const unsigned char*>(privkey.data()),
        privkey.size()));
    if (!pkey) {
        throw std::runtime_error("EVP_PKEY_new_raw_private_key(ED25519) failed");
    }

    UniqueMdCtx mctx(EVP_MD_CTX_new());
    if (!mctx) {
        throw std::runtime_error("EVP_MD_CTX_new failed");
    }

    if (EVP_DigestSignInit(mctx.get(), nullptr, nullptr, nullptr, pkey.get()) != 1) {
        throw std::runtime_error("EVP_DigestSignInit(ED25519) failed");
    }

    Signature64 sig{};
    std::size_t sig_len = sig.size();
    if (EVP_DigestSign(
            mctx.get(),
            reinterpret_cast<unsigned char*>(sig.data()),
            &sig_len,
            reinterpret_cast<const unsigned char*>(message.data()),
            message.size()) != 1 ||
        sig_len != sig.size()) {
        throw std::runtime_error("EVP_DigestSign(ED25519) failed");
    }

    return sig;
}

bool verify_bytes(
    const PublicKey& pubkey,
    std::span<const std::byte> message,
    std::span<const std::byte> signature) {
    if (signature.size() != 64U) {
        return false;
    }

    UniquePkey pkey(EVP_PKEY_new_raw_public_key(
        EVP_PKEY_ED25519,
        nullptr,
        reinterpret_cast<const unsigned char*>(pubkey.data()),
        pubkey.size()));
    if (!pkey) {
        return false;
    }

    UniqueMdCtx mctx(EVP_MD_CTX_new());
    if (!mctx) {
        return false;
    }

    if (EVP_DigestVerifyInit(mctx.get(), nullptr, nullptr, nullptr, pkey.get()) != 1) {
        return false;
    }

    const int rc = EVP_DigestVerify(
        mctx.get(),
        reinterpret_cast<const unsigned char*>(signature.data()),
        signature.size(),
        reinterpret_cast<const unsigned char*>(message.data()),
        message.size());
    return rc == 1;
}

void sign_event(Event& event, const PrivateKey& subkey_priv) {
    const Hash32 id = compute_event_id(event);
    const Signature64 sig = sign_bytes(subkey_priv, id);
    event.signature.assign(sig.begin(), sig.end());
}

bool verify_event_signature(const Event& event, const PublicKey& subkey_pub) {
    if (event.signature.size() != 64U) {
        return false;
    }
    const Hash32 id = compute_event_id(event);
    return verify_bytes(subkey_pub, id, event.signature);
}

Hash32 delegation_signing_digest(
    const PublicKey& master_pub,
    const PublicKey& subkey_pub,
    std::uint64_t expires_at) {
    std::vector<std::byte> preimage;
    preimage.reserve(18U + 32U + 32U + 8U);
    append_bytes(preimage, "REDOIT-DELEGATE-V1");
    append_span(preimage, master_pub);
    append_span(preimage, subkey_pub);
    append_be_u64(preimage, expires_at);
    return sha256(preimage);
}

Hash32 revocation_signing_digest(
    const PublicKey& master_pub,
    const Hash32& revoked_subkey_fp) {
    std::vector<std::byte> preimage;
    preimage.reserve(16U + 32U + 32U);
    append_bytes(preimage, "REDOIT-REVOKE-V1");
    append_span(preimage, master_pub);
    append_span(preimage, revoked_subkey_fp);
    return sha256(preimage);
}

std::vector<std::byte> serialize_identity(const Identity& id) {
    std::vector<std::byte> out;
    out.reserve(4U + 32U * 4U);
    append_span(out, kIdentityMagic);
    append_span(out, id.master.public_key);
    append_span(out, id.master.private_key);
    append_span(out, id.subkey.public_key);
    append_span(out, id.subkey.private_key);
    return out;
}

std::optional<Identity> deserialize_identity(std::span<const std::byte> bytes) {
    if (bytes.size() != 4U + 32U * 4U) {
        return std::nullopt;
    }
    if (!std::equal(kIdentityMagic.begin(), kIdentityMagic.end(), bytes.begin())) {
        return std::nullopt;
    }

    Identity id{};
    std::copy_n(bytes.subspan(4U, 32U).begin(), 32U, id.master.public_key.begin());
    std::copy_n(bytes.subspan(36U, 32U).begin(), 32U, id.master.private_key.begin());
    std::copy_n(bytes.subspan(68U, 32U).begin(), 32U, id.subkey.public_key.begin());
    std::copy_n(bytes.subspan(100U, 32U).begin(), 32U, id.subkey.private_key.begin());
    return id;
}

}  // namespace redoit::protocol_core
