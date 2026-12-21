#include <bof3/compat/shop.hpp>
#include <bof3/inventory_rules.hpp>
#include <bof3/shop_prices.hpp>
#include <bof3/types.hpp>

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

extern "C" bof3::i32 check_inventory();

const bof3::ShopPrices& session_shop() {
    static const bof3::ShopPrices rules;
    return rules;
}

extern "C" bof3::i32 check_shop_discounts();
extern "C" bof3::i32 check_shop_trades();
extern "C" bof3::i32 port_buy_price(bof3::i32 base, bof3::i32 percent);
extern "C" bof3::u32 port_sell_price(bof3::i32 category, bof3::i32 item, bof3::i32 antique);
extern "C" bof3::i32 shop_reference_buy(bof3::i32 base, bof3::i32 percent);
extern "C" bof3::u32 shop_reference_sell(bof3::u32 base, bof3::i32 category, bof3::i32 item, bof3::i32 antique);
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
    for (bof3::i32 base = 0; base <= 65535; ++base) {
        for (const bof3::u32 percent : {70u, 80u, 100u}) {
            const auto rate = static_cast<bof3::i32>(percent);
            const auto expected = shop_reference_buy(base, rate);
            if (buy_price(base, percent) != expected || port_buy_price(base, rate) != expected) return false;
        }
        for (const bof3::i32 item : {42, 43, 54, 55}) {
            for (const bof3::i32 category : {0, 1}) {
                for (const bof3::i32 antique : {0, 1}) {
                    const auto expected = shop_reference_sell(static_cast<bof3::u32>(base), category, item, antique);
                    if (sell_price(base, static_cast<bof3::u32>(category), static_cast<bof3::u32>(item),
                                   antique != 0) != expected ||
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
