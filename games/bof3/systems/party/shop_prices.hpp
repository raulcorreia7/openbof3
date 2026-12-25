#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <limits>

namespace bof3 {

struct ShopDiscounts {
    bool coupons{};
    bool flier{};
    bool accepts_flier{};
};

namespace detail::shop {
inline constexpr u32 kFlierDiscountPercent = 70u;
inline constexpr u32 kCouponDiscountPercent = 80u;
inline constexpr u32 kFullPricePercent = 100u;
inline constexpr i64 kPercentDivisor = 100;
inline constexpr u32 kAntiqueItemFirst = 43u;
inline constexpr u32 kAntiqueItemLast = 54u;
inline constexpr i64 kAntiqueSellMultiplier = 50;
} // namespace detail::shop

// A participating shop applies the flier instead of stacking both discounts.
[[nodiscard]] constexpr u32 ShopPricePercent(ShopDiscounts discounts) noexcept {
    if (discounts.flier && discounts.accepts_flier) return detail::shop::kFlierDiscountPercent;
    return discounts.coupons ? detail::shop::kCouponDiscountPercent : detail::shop::kFullPricePercent;
}

[[nodiscard]] constexpr i64 ShopBuyPrice(i64 base, u32 percent) noexcept {
    if (base < 0 || percent > detail::shop::kFullPricePercent) return -1;
    const auto pct = static_cast<i64>(percent);
    return std::max<i64>(1, (base / detail::shop::kPercentDivisor) * pct +
                                (base % detail::shop::kPercentDivisor) * pct / detail::shop::kPercentDivisor);
}

[[nodiscard]] constexpr i64 ShopSellPrice(i64 base, u32 category, u32 item, bool antique) noexcept {
    if (base < 0) return -1;
    if (antique && category == 0u && item >= detail::shop::kAntiqueItemFirst &&
        item <= detail::shop::kAntiqueItemLast) {
        if (base > std::numeric_limits<i64>::max() / detail::shop::kAntiqueSellMultiplier) return -1;
        return base * detail::shop::kAntiqueSellMultiplier;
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
