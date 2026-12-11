#include "protocol_core/pow.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#include "protocol_core/cbor.hpp"
#include "protocol_core/hash.hpp"

namespace redoit::protocol_core {

namespace {

struct EvpMdCtxDeleter {
    void operator()(EVP_MD_CTX* ctx) const noexcept {
        EVP_MD_CTX_free(ctx);
    }
};

using UniqueMdCtx = std::unique_ptr<EVP_MD_CTX, EvpMdCtxDeleter>;

[[nodiscard]] UniqueMdCtx make_md_ctx() {
    UniqueMdCtx ctx(EVP_MD_CTX_new());
    if (!ctx) {
        throw std::runtime_error("EVP_MD_CTX_new failed");
    }
    return ctx;
}

}  // namespace

std::uint32_t count_leading_zero_bits(const Hash32& hash) noexcept {
    std::uint32_t total = 0;
    for (const std::byte b : hash) {
        const auto val = std::to_integer<std::uint8_t>(b);
        if (val == 0U) {
            total += 8U;
            continue;
        }
        for (int bit = 7; bit >= 0; --bit) {
            if (((val >> static_cast<unsigned>(bit)) & 1U) != 0U) {
                return total;
            }
            ++total;
        }
    }
    return total;
}

bool meets_pow_difficulty(const Hash32& hash, std::uint32_t difficulty_bits) noexcept {
    if (difficulty_bits > 256U) {
        return false;
    }

    unsigned int accumulated = 0U;
    for (std::size_t i = 0; i < hash.size(); ++i) {
        const auto bit_start = static_cast<std::uint32_t>(i * 8U);
        unsigned int mask = 0U;
        if (difficulty_bits >= bit_start + 8U) {
            mask = 0xFFU;
        } else if (difficulty_bits > bit_start) {
            const std::uint32_t rem = difficulty_bits - bit_start;
            mask = (0xFFU << (8U - rem)) & 0xFFU;
        }

        const unsigned int byte_val = std::to_integer<unsigned int>(hash[i]);
        accumulated |= (byte_val & mask);
    }

    return accumulated == 0U;
}

bool verify_event_pow(const Event& event, std::uint32_t difficulty_bits) {
    if (difficulty_bits > 256U) {
        return false;
    }
    const Hash32 id = compute_event_id(event);
    return meets_pow_difficulty(id, difficulty_bits);
}

MineResult mine_pow(
    Event& event,
    std::uint32_t difficulty_bits,
    std::uint32_t num_threads,
    std::uint64_t start_nonce) {
    if (difficulty_bits > 256U) {
        return MineResult{};
    }

    const std::uint32_t worker_count =
        num_threads == 0U ? std::max(1U, std::thread::hardware_concurrency()) : num_threads;

    const std::vector<std::byte> prefix = encode_event_unsigned_prefix(event);
    UniqueMdCtx base_ctx = make_md_ctx();
    if (EVP_DigestInit_ex(base_ctx.get(), EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("EVP_DigestInit_ex failed");
    }
    if (EVP_DigestUpdate(base_ctx.get(), prefix.data(), prefix.size()) != 1) {
        throw std::runtime_error("EVP_DigestUpdate(prefix) failed");
    }

    std::atomic<bool> found{false};
    std::mutex win_mutex;
    MineResult result{};

    auto worker = [&](std::uint32_t thread_idx) {
        if (static_cast<std::uint64_t>(thread_idx) >
            std::numeric_limits<std::uint64_t>::max() - start_nonce) {
            return;
        }

        UniqueMdCtx ctx = make_md_ctx();
        std::vector<std::byte> nonce_cbor;
        nonce_cbor.reserve(9U);
        std::uint64_t nonce = start_nonce + static_cast<std::uint64_t>(thread_idx);

        while (!found.load(std::memory_order_relaxed)) {
            nonce_cbor.clear();
            append_cbor_uint(nonce_cbor, nonce);

            if (EVP_MD_CTX_copy_ex(ctx.get(), base_ctx.get()) != 1) {
                return;
            }
            if (EVP_DigestUpdate(ctx.get(), nonce_cbor.data(), nonce_cbor.size()) != 1) {
                return;
            }

            Hash32 candidate{};
            unsigned int digest_len = 0U;
            if (EVP_DigestFinal_ex(
                    ctx.get(),
                    reinterpret_cast<unsigned char*>(candidate.data()),
                    &digest_len) != 1 ||
                digest_len != candidate.size()) {
                return;
            }

            if (meets_pow_difficulty(candidate, difficulty_bits)) {
                std::lock_guard<std::mutex> lock(win_mutex);
                if (!found.load(std::memory_order_relaxed)) {
                    result.found = true;
                    result.nonce = nonce;
                    result.event_id = candidate;
                    found.store(true, std::memory_order_release);
                }
                return;
            }

            if (std::numeric_limits<std::uint64_t>::max() - nonce <
                static_cast<std::uint64_t>(worker_count)) {
                return;
            }
            nonce += static_cast<std::uint64_t>(worker_count);
        }
    };

    if (worker_count == 1U) {
        worker(0U);
    } else {
        std::vector<std::thread> threads;
        threads.reserve(worker_count);
        for (std::uint32_t i = 0; i < worker_count; ++i) {
            threads.emplace_back(worker, i);
        }
        for (auto& t : threads) {
            t.join();
        }
    }

    if (result.found) {
        event.nonce = result.nonce;
    }
    return result;
}

}  // namespace redoit::protocol_core
