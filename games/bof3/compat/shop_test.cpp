#include <bof3/compat/shop.hpp>

#include <cstdio>
#include <initializer_list>

#ifdef COMPAT_NATIVE_SHOP
extern "C" int shop_reference_buy(int base, int percent);
extern "C" unsigned shop_reference_sell(unsigned base, int category, int item, int antique);
#endif

bool check_shop_prices() {
    using namespace bof3::compat;
    static_assert(buy_price(0, 100) == 1 && buy_price(19, 70) == 13 && buy_price(19, 80) == 15);
    static_assert(sell_price(1, 0, 43, false) == 0 && sell_price(17, 0, 43, true) == 850);
    static_assert(sell_price(17, 1, 43, true) == 8 && sell_price(17, 0, 55, true) == 8);
#ifdef COMPAT_NATIVE_SHOP
    for (int base = 0; base <= 65535; ++base) {
        for (const int percent : {70, 80, 100})
            if (buy_price(base, percent) != shop_reference_buy(base, percent)) return false;
        for (const int item : {42, 43, 54, 55}) {
            for (const int category : {0, 1}) {
                for (const int antique : {0, 1}) {
                    if (sell_price(base, category, item, antique != 0) !=
                        shop_reference_sell(base, category, item, antique))
                        return false;
                }
            }
        }
    }
    std::puts("Matched Enhanced shop prices for all 65536 base prices, three rates and sixteen resale cases");
#endif
    return true;
}
