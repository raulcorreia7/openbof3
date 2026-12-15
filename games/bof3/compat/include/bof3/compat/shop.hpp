#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace bof3::compat {

// The shop uses integer percent with a minimum purchase price of one Zenny.
// Splitting the product allows custom prices to use the full signed range.
constexpr std::int64_t buy_price(std::int64_t base, unsigned percent) {
    if (base < 0 || percent > 100) return -1;
    return std::max<std::int64_t>(1, (base / 100) * percent + (base % 100) * percent / 100);
}

constexpr std::int64_t sell_price(std::int64_t base, unsigned category, unsigned item, bool antique) {
    if (base < 0) return -1;
    if (antique && category == 0 && item >= 43 && item <= 54) {
        if (base > std::numeric_limits<std::int64_t>::max() / 50) return -1;
        return base * 50;
    }
    return base / 2;
}

} // namespace bof3::compat
