#include "protocol_core/hash.hpp"

#include <openssl/evp.h>

#include <stdexcept>

#include "protocol_core/cbor.hpp"

namespace redoit::protocol_core {

Hash32 sha256(std::span<const std::byte> data) {
    Hash32 digest{};
    unsigned int digest_len = 0;

    const int ok = EVP_Digest(
        data.data(),
        data.size(),
        reinterpret_cast<unsigned char*>(digest.data()),
        &digest_len,
        EVP_sha256(),
        nullptr);

    if (ok != 1 || digest_len != digest.size()) {
        throw std::runtime_error("OpenSSL EVP_Digest(SHA-256) failed");
    }

    return digest;
}

Hash32 compute_event_id(const Event& event) {
    const auto unsigned_bytes = encode_event_unsigned(event);
    return sha256(unsigned_bytes);
}

}  // namespace redoit::protocol_core
