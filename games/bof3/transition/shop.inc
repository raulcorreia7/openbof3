#include "session_shop.h"

MATCH static void Shop_PickPricePercent(u16* result_code) {
    int coupons = 0;
    int i;
    for (i = 0; i < Party_CountOrder(PARTY_ORDER_FIELD); ++i) {
        const Character* entry = &g_SaveData.characters[g_Game.members[i].character_index];
        if (entry->equip.accessories[0] == ACCESSORY_COUPONS || entry->equip.accessories[1] == ACCESSORY_COUPONS) {
            coupons = 1;
            break;
        }
    }
    const int flier = Item_VitalHas(VITAL_ITEM_FLIER) & BYTE_MASK;
    const int accepts = g_ShopStockParam == SHOP_GENMEL_EQUIPMENT || g_ShopStockParam == SHOP_GENMEL_ITEMS;
    *result_code = (u16)session_shop_percent(coupons, flier, accepts);
}

MATCH s32 Shop_ApplyPercent(s32 value, s32 percent) {
    return session_shop_buy(value, percent & HALF_MASK);
}

MATCH u32 Shop_GetSellPrice(ItemCategory category, s32 item_id, s32 antique_shop) {
    const s32 group = category & BYTE_MASK;
    const s32 item = item_id & BYTE_MASK;
    const u32 value = Item_GetPrice(group, item) & HALF_MASK;
    const u32 price = session_shop_sell(value, group, item, antique_shop & BYTE_MASK);
    return HOOK_VALUE(HOOK_PRICE_SELL, price, group, item_id);
}
