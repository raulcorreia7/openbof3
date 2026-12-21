#include <bof3/shop_prices.hpp>
#include <bof3/types.hpp>

#include "session_shop.h"

#include <algorithm>
#include <limits>

using bof3::i64;

bof3::i32 session_shop_reply(bof3::i32 yes, bof3::i32 confirm, bof3::i32 cancel) {
    return static_cast<bof3::i32>(session_shop().reply(yes != 0, confirm != 0, cancel != 0));
}

bof3::u32 session_shop_delta(bof3::i32 selling, bof3::i32 price, bof3::u32 count) {
    const auto side = selling ? bof3::ShopSide::Sell : bof3::ShopSide::Buy;
    // The provider adds the result to the original unsigned wallet before the sale limit hook.
    return static_cast<bof3::u32>(session_shop().trade_delta(side, price, count));
}

bof3::i32 session_shop_offer_equip(bof3::i32 offers, bof3::i32 equipment, bof3::i32 fishing_gear) {
    return session_shop().offer_equip(offers != 0, equipment != 0, fishing_gear != 0);
}

bof3::u32 session_shop_percent(bof3::i32 coupons, bof3::i32 flier, bof3::i32 accepts_flier) {
    return session_shop().percent({coupons != 0, flier != 0, accepts_flier != 0});
}

bof3::i32 session_shop_buy(bof3::i32 base, bof3::u32 percent) {
    const auto price = session_shop().buy(base, percent);
    return static_cast<bof3::i32>(std::clamp<i64>(price, 1, std::numeric_limits<bof3::i32>::max()));
}

bof3::u32 session_shop_sell(bof3::u32 base, bof3::u32 category, bof3::u32 item, bof3::i32 antique) {
    const auto price = session_shop().sell(base, category, item, antique != 0);
    return static_cast<bof3::u32>(std::clamp<i64>(price, 0, std::numeric_limits<bof3::u32>::max()));
}
