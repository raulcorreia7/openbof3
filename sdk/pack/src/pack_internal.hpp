#pragma once

#include <openbof/sdk/pack.hpp>

#include <algorithm>

namespace openbof::detail {

[[nodiscard]] constexpr bool IsLowerHex(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
}

[[nodiscard]] inline bool IsSha256Hex(StrView text) noexcept {
    return text.size() == 64u && std::ranges::all_of(text, IsLowerHex);
}

} // namespace openbof::detail
