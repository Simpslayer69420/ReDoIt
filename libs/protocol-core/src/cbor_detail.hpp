#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace redoit::protocol_core::detail {

inline constexpr std::uint8_t kMajorUint = 0U;
inline constexpr std::uint8_t kMajorBstr = 2U;
inline constexpr std::uint8_t kMajorTstr = 3U;
inline constexpr std::uint8_t kMajorArray = 4U;
inline constexpr std::uint8_t kMajorMap = 5U;
inline constexpr std::uint8_t kMajorSimple = 7U;

inline constexpr std::uint8_t kSimpleFalse = 20U;
inline constexpr std::uint8_t kSimpleTrue = 21U;

inline constexpr std::uint8_t kAiOneByte = 24U;
inline constexpr std::uint8_t kAiTwoBytes = 25U;
inline constexpr std::uint8_t kAiFourBytes = 26U;
inline constexpr std::uint8_t kAiEightBytes = 27U;

inline void append_head(std::vector<std::byte>& out, std::uint8_t major_type, std::uint64_t arg) {
    const auto major_shifted = static_cast<std::uint8_t>(major_type << 5U);
    if (arg < 24ULL) {
        out.push_back(static_cast<std::byte>(major_shifted | static_cast<std::uint8_t>(arg)));
        return;
    }
    if (arg <= std::numeric_limits<std::uint8_t>::max()) {
        out.push_back(static_cast<std::byte>(major_shifted | kAiOneByte));
        out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(arg)));
        return;
    }
    if (arg <= std::numeric_limits<std::uint16_t>::max()) {
        out.push_back(static_cast<std::byte>(major_shifted | kAiTwoBytes));
        out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(arg >> 8U)));
        out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(arg & 0xFFU)));
        return;
    }
    if (arg <= std::numeric_limits<std::uint32_t>::max()) {
        out.push_back(static_cast<std::byte>(major_shifted | kAiFourBytes));
        for (int shift = 24; shift >= 0; shift -= 8) {
            out.push_back(static_cast<std::byte>(
                static_cast<std::uint8_t>((arg >> static_cast<unsigned>(shift)) & 0xFFULL)));
        }
        return;
    }
    out.push_back(static_cast<std::byte>(major_shifted | kAiEightBytes));
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::byte>(
            static_cast<std::uint8_t>((arg >> static_cast<unsigned>(shift)) & 0xFFULL)));
    }
}

inline void append_uint(std::vector<std::byte>& out, std::uint64_t value) {
    append_head(out, kMajorUint, value);
}

inline void append_bstr(std::vector<std::byte>& out, std::span<const std::byte> bytes) {
    append_head(out, kMajorBstr, bytes.size());
    out.insert(out.end(), bytes.begin(), bytes.end());
}

inline void append_tstr(std::vector<std::byte>& out, std::string_view text) {
    append_head(out, kMajorTstr, text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::byte>(static_cast<unsigned char>(ch)));
    }
}

inline void append_bool(std::vector<std::byte>& out, bool value) {
    const auto ai = value ? kSimpleTrue : kSimpleFalse;
    out.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(kMajorSimple << 5U) | ai));
}

class StrictCborReader {
public:
    explicit StrictCborReader(std::span<const std::byte> input) noexcept : buf_(input) {}

    [[nodiscard]] std::size_t position() const noexcept {
        return pos_;
    }

    [[nodiscard]] std::size_t remaining() const noexcept {
        return buf_.size() - pos_;
    }

    [[nodiscard]] std::span<const std::byte> slice(std::size_t start, std::size_t end) const noexcept {
        return buf_.subspan(start, end - start);
    }

    [[nodiscard]] bool read_head(std::uint8_t expected_major, std::uint64_t& out_arg) noexcept {
        if (pos_ >= buf_.size()) {
            return false;
        }
        const auto initial = std::to_integer<std::uint8_t>(buf_[pos_]);
        ++pos_;

        const auto major = static_cast<std::uint8_t>(initial >> 5U);
        const auto ai = static_cast<std::uint8_t>(initial & 0x1FU);
        if (major != expected_major) {
            return false;
        }

        if (ai < kAiOneByte) {
            out_arg = static_cast<std::uint64_t>(ai);
            return true;
        }

        std::size_t extra_bytes = 0;
        std::uint64_t min_canonical = 0;
        if (ai == kAiOneByte) {
            extra_bytes = 1U;
            min_canonical = 24ULL;
        } else if (ai == kAiTwoBytes) {
            extra_bytes = 2U;
            min_canonical = static_cast<std::uint64_t>(std::numeric_limits<std::uint8_t>::max()) + 1ULL;
        } else if (ai == kAiFourBytes) {
            extra_bytes = 4U;
            min_canonical = static_cast<std::uint64_t>(std::numeric_limits<std::uint16_t>::max()) + 1ULL;
        } else if (ai == kAiEightBytes) {
            extra_bytes = 8U;
            min_canonical = static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) + 1ULL;
        } else {
            return false;
        }

        if (extra_bytes > remaining()) {
            return false;
        }

        std::uint64_t val = 0;
        for (const std::byte b : buf_.subspan(pos_, extra_bytes)) {
            val = (val << 8U) | static_cast<std::uint64_t>(std::to_integer<std::uint8_t>(b));
        }
        pos_ += extra_bytes;

        if (val < min_canonical) {
            return false;
        }

        out_arg = val;
        return true;
    }

    [[nodiscard]] bool read_uint(std::uint64_t& out) noexcept {
        return read_head(kMajorUint, out);
    }

    [[nodiscard]] bool read_bstr(std::span<const std::byte>& out) noexcept {
        std::uint64_t len = 0;
        if (!read_head(kMajorBstr, len) || len > remaining()) {
            return false;
        }
        out = buf_.subspan(pos_, static_cast<std::size_t>(len));
        pos_ += static_cast<std::size_t>(len);
        return true;
    }

    [[nodiscard]] bool read_tstr(std::string& out) {
        std::uint64_t len = 0;
        if (!read_head(kMajorTstr, len) || len > remaining()) {
            return false;
        }
        const auto span = buf_.subspan(pos_, static_cast<std::size_t>(len));
        pos_ += static_cast<std::size_t>(len);
        out.clear();
        out.reserve(span.size());
        for (const std::byte b : span) {
            out.push_back(static_cast<char>(std::to_integer<unsigned char>(b)));
        }
        return true;
    }

    [[nodiscard]] bool read_bool(bool& out) noexcept {
        if (pos_ >= buf_.size()) {
            return false;
        }
        const auto initial = std::to_integer<std::uint8_t>(buf_[pos_]);
        ++pos_;
        if (initial == static_cast<std::uint8_t>((kMajorSimple << 5U) | kSimpleFalse)) {
            out = false;
            return true;
        }
        if (initial == static_cast<std::uint8_t>((kMajorSimple << 5U) | kSimpleTrue)) {
            out = true;
            return true;
        }
        return false;
    }

private:
    std::span<const std::byte> buf_;
    std::size_t pos_ = 0;
};

}  // namespace redoit::protocol_core::detail
