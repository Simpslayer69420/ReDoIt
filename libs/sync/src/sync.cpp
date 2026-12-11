#include "sync/sync.hpp"

#include "protocol_core/version.hpp"

namespace redoit::sync {

std::uint32_t protocol_version() noexcept {
    return redoit::protocol_core::kProtocolVersion;
}

}  // namespace redoit::sync
