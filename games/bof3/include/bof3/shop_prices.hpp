#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <limits>

namespace bof3 {

struct ShopDiscounts {
    bool coupons{};
    bool flier{};
    bool accepts_flier{};
};

// A participating shop applies the flier instead of stacking both discounts.
[[nodiscard]] constexpr u32 ShopPricePercent(ShopDiscounts discounts) noexcept {
    if (discounts.flier && discounts.accepts_flier) return 70;
    return discounts.coupons ? 80u : 100u;
}

[[nodiscard]] constexpr i64 ShopBuyPrice(i64 base, u32 percent) noexcept {
    if (base < 0 || percent > 100u) return -1;
    const auto pct = static_cast<i64>(percent);
    return std::max<i64>(1, (base / 100) * pct + (base % 100) * pct / 100);
}

[[nodiscard]] constexpr i64 ShopSellPrice(i64 base, u32 category, u32 item, bool antique) noexcept {
    if (base < 0) return -1;
    if (antique && category == 0u && item >= 43u && item <= 54u) {
        if (base > std::numeric_limits<i64>::max() / 50) return -1;
        return base * 50;
    }
    return base / 2;
}

enum class ShopReply : i8 { Reject = -1, Wait, Accept };
enum class ShopSide : u8 { Buy, Sell };

[[nodiscard]] constexpr ShopReply ShopReply(bool yes, bool confirm, bool cancel) noexcept {
    if (confirm) return yes ? ShopReply::Accept : ShopReply::Reject;
    return cancel ? ShopReply::Reject : ShopReply::Wait;
}

[[nodiscard]] constexpr i64 ShopTradeDelta(ShopSide side, i32 price, u32 count) noexcept {
    const auto value = static_cast<i64>(price) * count;
    return side == ShopSide::Buy ? -value : value;
}

[[nodiscard]] constexpr bool ShopOfferEquip(bool offers, bool equipment, bool fishing_gear) noexcept {
    return offers && equipment && !fishing_gear;
}

// The stock list, checkout and resale screens consult the same world rules.
struct ShopPrices {
    decltype(&ShopPricePercent) percent{ShopPricePercent};
    decltype(&ShopBuyPrice) buy{ShopBuyPrice};
    decltype(&ShopSellPrice) sell{ShopSellPrice};
    decltype(&ShopReply) reply{ShopReply};
    decltype(&ShopTradeDelta) trade_delta{ShopTradeDelta};
    decltype(&ShopOfferEquip) offer_equip{ShopOfferEquip};

    [[nodiscard]] bool Valid() const noexcept { return percent && buy && sell && reply && trade_delta && offer_equip; }
};

} // namespace bof3
