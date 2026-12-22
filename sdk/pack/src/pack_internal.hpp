#pragma once

#include <openbof/sdk/pack.hpp>

#include <algorithm>

namespace openbof::detail {

[[nodiscard]] constexpr bool is_lower_hex(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
}

[[nodiscard]] inline bool is_sha256_hex(StrView text) noexcept {
    return text.size() == 64u && std::ranges::all_of(text, is_lower_hex);
}

} // namespace openbof::detail
