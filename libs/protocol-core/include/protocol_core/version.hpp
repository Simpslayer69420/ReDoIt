#pragma once

#include <cstdint>
#include <string_view>

namespace redoit::protocol_core {

inline constexpr std::uint32_t kProtocolVersion = 1;

/**
 * Returns the protocol-core library semantic version string.
 */
[[nodiscard]] std::string_view version_string() noexcept;

}  // namespace redoit::protocol_core
