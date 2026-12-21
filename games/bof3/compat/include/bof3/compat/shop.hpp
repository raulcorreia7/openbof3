#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <limits>

namespace bof3::compat {

// The shop uses integer percent with a minimum purchase price of one Zenny.
// Splitting the product allows custom prices to use the full signed range.
constexpr i64 buy_price(i64 base, u32 percent) {
    if (base < 0 || percent > 100) return -1;
    return std::max<i64>(1, (base / 100) * percent + (base % 100) * percent / 100);
}

constexpr i64 sell_price(i64 base, u32 category, u32 item, bool antique) {
    if (base < 0) return -1;
    if (antique && category == 0 && item >= 43 && item <= 54) {
        if (base > std::numeric_limits<i64>::max() / 50) return -1;
        return base * 50;
    }
    return base / 2;
}

} // namespace bof3::compat
