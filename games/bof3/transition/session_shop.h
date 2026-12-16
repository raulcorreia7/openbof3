#pragma once

#ifdef __cplusplus
namespace bof3 {
struct ShopPrices;
}
const bof3::ShopPrices& session_shop();

extern "C" {
#endif

int session_shop_reply(int yes, int confirm, int cancel);
unsigned session_shop_delta(int selling, int price, unsigned count);
int session_shop_offer_equip(int offers, int equipment, int fishing_gear);
unsigned session_shop_percent(int coupons, int flier, int accepts_flier);
int session_shop_buy(int base, unsigned percent);
unsigned session_shop_sell(unsigned base, unsigned category, unsigned item, int antique);

#ifdef __cplusplus
}
#endif
