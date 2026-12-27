#pragma once

#include "pack.hpp"

#include <algorithm>

namespace sdk::detail {

[[nodiscard]] constexpr bool IsLowerHex(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
}

inline constexpr usize kSha256HexLength = 64u;

[[nodiscard]] inline bool IsSha256Hex(StrView text) noexcept {
    return text.size() == kSha256HexLength && std::ranges::all_of(text, IsLowerHex);
}

} // namespace sdk::detail
