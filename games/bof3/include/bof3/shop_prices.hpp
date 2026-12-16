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

enum class ShopReply : std::int8_t { Reject = -1, Wait, Accept };
enum class ShopSide : std::uint8_t { Buy, Sell };

[[nodiscard]] constexpr ShopReply shop_reply(bool yes, bool confirm, bool cancel) noexcept {
    if (confirm) return yes ? ShopReply::Accept : ShopReply::Reject;
    return cancel ? ShopReply::Reject : ShopReply::Wait;
}

[[nodiscard]] constexpr std::int64_t shop_trade_delta(ShopSide side, std::int32_t price, std::uint32_t count) noexcept {
    const auto value = static_cast<std::int64_t>(price) * count;
    return side == ShopSide::Buy ? -value : value;
}

[[nodiscard]] constexpr bool shop_offer_equip(bool offers, bool equipment, bool fishing_gear) noexcept {
    return offers && equipment && !fishing_gear;
}

// The stock list, checkout and resale screens consult the same world rules.
struct ShopPrices {
    decltype(&shop_price_percent) percent{shop_price_percent};
    decltype(&shop_buy_price) buy{shop_buy_price};
    decltype(&shop_sell_price) sell{shop_sell_price};
    decltype(&shop_reply) reply{shop_reply};
    decltype(&shop_trade_delta) trade_delta{shop_trade_delta};
    decltype(&shop_offer_equip) offer_equip{shop_offer_equip};

    [[nodiscard]] bool valid() const noexcept { return percent && buy && sell && reply && trade_delta && offer_equip; }
};

} // namespace bof3
