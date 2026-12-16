#include <bof3/shop_prices.hpp>

#include "session_shop.h"

#include <algorithm>
#include <limits>

int session_shop_reply(int yes, int confirm, int cancel) {
    return static_cast<int>(session_shop().reply(yes != 0, confirm != 0, cancel != 0));
}

unsigned session_shop_delta(int selling, int price, unsigned count) {
    const auto side = selling ? bof3::ShopSide::Sell : bof3::ShopSide::Buy;
    // The provider adds the result to the original unsigned wallet before the sale limit hook.
    return static_cast<unsigned>(session_shop().trade_delta(side, price, count));
}

int session_shop_offer_equip(int offers, int equipment, int fishing_gear) {
    return session_shop().offer_equip(offers != 0, equipment != 0, fishing_gear != 0);
}

unsigned session_shop_percent(int coupons, int flier, int accepts_flier) {
    return session_shop().percent({coupons != 0, flier != 0, accepts_flier != 0});
}

int session_shop_buy(int base, unsigned percent) {
    const auto price = session_shop().buy(base, percent);
    return static_cast<int>(std::clamp<std::int64_t>(price, 1, std::numeric_limits<int>::max()));
}

unsigned session_shop_sell(unsigned base, unsigned category, unsigned item, int antique) {
    const auto price = session_shop().sell(base, category, item, antique != 0);
    return static_cast<unsigned>(std::clamp<std::int64_t>(price, 0, std::numeric_limits<unsigned>::max()));
}
