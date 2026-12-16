#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace bof3 {

struct ShopDiscounts {
    bool coupons{};
    bool flier{};
    bool accepts_flier{};
};

// A participating shop applies the flier instead of stacking both discounts.
[[nodiscard]] constexpr unsigned shop_price_percent(ShopDiscounts discounts) noexcept {
    if (discounts.flier && discounts.accepts_flier) return 70;
    return discounts.coupons ? 80u : 100u;
}

[[nodiscard]] constexpr std::int64_t shop_buy_price(std::int64_t base, std::uint32_t percent) noexcept {
    if (base < 0 || percent > 100u) return -1;
    const auto pct = static_cast<std::int64_t>(percent);
    return std::max<std::int64_t>(1, (base / 100) * pct + (base % 100) * pct / 100);
}

[[nodiscard]] constexpr std::int64_t shop_sell_price(std::int64_t base, std::uint32_t category, std::uint32_t item,
                                                     bool antique) noexcept {
    if (base < 0) return -1;
    if (antique && category == 0u && item >= 43u && item <= 54u) {
        if (base > std::numeric_limits<std::int64_t>::max() / 50) return -1;
        return base * 50;
    }
    return base / 2;
}

// The stock list, checkout and resale screens consult the same world rules.
struct ShopPrices {
    decltype(&shop_price_percent) percent{shop_price_percent};
    decltype(&shop_buy_price) buy{shop_buy_price};
    decltype(&shop_sell_price) sell{shop_sell_price};

    [[nodiscard]] bool valid() const noexcept { return percent && buy && sell; }
};

} // namespace bof3
