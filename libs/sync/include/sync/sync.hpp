#pragma once

#include <cstdint>

namespace redoit::sync {

/**
 * Returns the protocol version expected by the sync layer.
 */
[[nodiscard]] std::uint32_t protocol_version() noexcept;

}  // namespace redoit::sync
