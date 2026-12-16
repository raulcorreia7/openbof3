#include <bof3/shop_prices.hpp>

#include "session_shop.h"

#include <algorithm>
#include <limits>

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
