#include "protocol_core/types.hpp"

#include <array>

namespace redoit::protocol_core {

namespace {

[[nodiscard]] constexpr int hex_nibble(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

}  // namespace

std::string to_hex(std::span<const std::byte> bytes) {
    static constexpr std::array<char, 16> kHexDigits{
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'a', 'b', 'c', 'd', 'e', 'f',
    };

    std::string out;
    out.reserve(bytes.size() * 2U);
    for (const std::byte b : bytes) {
        const auto v = std::to_integer<std::uint8_t>(b);
        out.push_back(kHexDigits[static_cast<std::size_t>(v >> 4U)]);
        out.push_back(kHexDigits[static_cast<std::size_t>(v & 0x0FU)]);
    }
    return out;
}

std::optional<std::vector<std::byte>> from_hex(std::string_view hex) {
    if ((hex.size() % 2U) != 0U) {
        return std::nullopt;
    }

    std::vector<std::byte> out;
    out.reserve(hex.size() / 2U);
    for (std::size_t i = 0; i < hex.size(); i += 2U) {
        const int hi = hex_nibble(hex[i]);
        const int lo = hex_nibble(hex[i + 1U]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        const auto byte_val = static_cast<std::uint8_t>((hi << 4) | lo);
        out.push_back(static_cast<std::byte>(byte_val));
    }
    return out;
}

}  // namespace redoit::protocol_core
