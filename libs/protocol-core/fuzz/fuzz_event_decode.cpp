#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "protocol_core/cbor.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto bytes = std::as_bytes(std::span{data, size});
    const auto decoded = redoit::protocol_core::decode_event_signed(bytes);
    if (decoded.ok()) {
        const auto reencoded = redoit::protocol_core::encode_event_signed(decoded.value());
        if (reencoded.size() != bytes.size() ||
            !std::equal(reencoded.begin(), reencoded.end(), bytes.begin())) {
            std::abort();
        }
    }
    return 0;
}
