#include <bof3/compat/shop.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/shop_prices.hpp>

#include <array>
#include <cstdio>
#include <initializer_list>
#include <limits>

#ifdef COMPAT_NATIVE_SHOP
  #include "session_inventory.h"
  #include "session_shop.h"

const bof3::InventoryRules& session_inventory() {
    static constexpr bof3::InventoryRules rules{};
    return rules;
}

extern "C" int check_inventory();

const bof3::ShopPrices& session_shop() {
    static const bof3::ShopPrices rules;
    return rules;
}

extern "C" int check_shop_discounts();
extern "C" int check_shop_trades();
extern "C" int port_buy_price(int base, int percent);
extern "C" unsigned port_sell_price(int category, int item, int antique);
extern "C" int shop_reference_buy(int base, int percent);
extern "C" unsigned shop_reference_sell(unsigned base, int category, int item, int antique);
#endif

bool check_shop_prices() {
    using namespace bof3::compat;
    static_assert(bof3::shop_trade_delta(bof3::ShopSide::Buy, 3000000, 100000) == -300000000000LL);
    static_assert(bof3::shop_trade_delta(bof3::ShopSide::Sell, 3000000, 100000) == 300000000000LL);
    using Rules = bof3::InventoryRules;
    using Value = Rules::Quantity;
    constexpr Value key = 100000;
    constexpr Value maximum = std::numeric_limits<Value>::max();
    std::array<Value, 1024> ids{};
    std::array<Value, 1024> counts{};
    ids.back() = key;
    counts.back() = maximum - 3;
    static_assert(Rules::credit({maximum - 1, maximum}, 20, true).held == maximum);
    static_assert(Rules::credit({10000000, 4}, 30000000000, false).earned == 4);
    static_assert(Rules::credit({10000000, 4}, 30000000000, true).held == 30010000000);
    constexpr Rules::Fishing fishing{key, key, maximum};
    static_assert(fishing.count(key) == maximum);
    const Rules rules;
    const Rules::Row<Value> row{ids, counts};
    const Rules::Gear<Value> gear{key, ids, counts};
    if (gear.count(Rules::Group::Armor, key) != 1 || gear.count(Rules::Group::Weapon, key) != 1) return false;
    if (rules.add(row, key, 4) != Rules::Result::Rejected || row.count(key) != maximum ||
        !rules.remove(row, key, maximum) || ids.back() || row.count(key) ||
        rules.add(row, key, 1000000) != Rules::Result::Inserted || row.count(key) != 1000000)
        return false;
    static_assert(bof3::shop_price_percent({true, true, false}) == 80);
    static_assert(bof3::shop_price_percent({true, true, true}) == 70);
    static_assert(buy_price(0, 100) == 1 && buy_price(19, 70) == 13 && buy_price(19, 80) == 15);
    static_assert(sell_price(1, 0, 43, false) == 0 && sell_price(17, 0, 43, true) == 850);
    static_assert(sell_price(17, 1, 43, true) == 8 && sell_price(17, 0, 55, true) == 8);
#ifdef COMPAT_NATIVE_SHOP
    if (!check_inventory()) return false;
    if (!check_shop_discounts() || !check_shop_trades()) return false;
    for (int base = 0; base <= 65535; ++base) {
        for (const unsigned percent : {70u, 80u, 100u}) {
            const auto rate = static_cast<int>(percent);
            const auto expected = shop_reference_buy(base, rate);
            if (buy_price(base, percent) != expected || port_buy_price(base, rate) != expected) return false;
        }
        for (const int item : {42, 43, 54, 55}) {
            for (const int category : {0, 1}) {
                for (const int antique : {0, 1}) {
                    const auto expected = shop_reference_sell(static_cast<unsigned>(base), category, item, antique);
                    if (sell_price(base, static_cast<unsigned>(category), static_cast<unsigned>(item), antique != 0) !=
                            expected ||
                        port_sell_price(category, item, antique) != expected)
                        return false;
                }
            }
        }
    }
    std::puts("Matched shop discounts, purchases and resale against Enhanced for all 65536 base prices");
#endif
    return true;
}
