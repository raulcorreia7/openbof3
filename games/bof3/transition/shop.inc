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

// The prompt is positioned before navigation. Confirm reads the updated cursor
// in the same tick, and the payment chime precedes both inventory providers.
static void session_confirm_trade(int selling) {
    int reply;
    UI_MessageSetVariable(0, 12, Item_GetRecord(g_ShopItemCategory, g_ShopItemId));
    g_ShopHeaderMessageId = selling ? 0x52 : 0x49;
    g_UIPanelTasks[21].active = 1;
    g_UIPanelTasks[21].pos.vx = g_UIPanelTasks[0].pos.vx + (1 - g_MenuYesNoCursor) * 32 + 0xDE;
    g_UIPanelTasks[21].pos.vy = g_UIPanelTasks[0].pos.vy + 5;
    if (g_PadStates[0].pressed & (PADLright | PADLleft)) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 0));
        g_MenuYesNoCursor ^= 1;
    }
    reply = session_shop_reply(g_MenuYesNoCursor, g_PadStates[0].pressed & g_InputMasks[MENU_INPUT_CONFIRM],
                               g_PadStates[0].pressed & g_InputMasks[MENU_INPUT_CANCEL]);
    if (reply == 0) return;
    if (reply < 0) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 6));
    } else {
        u32 balance;
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
        balance = g_SaveData.zenny + session_shop_delta(selling, g_ShopItemPrice, g_ShopItemCount);
        g_SaveData.zenny = balance;
        if (selling) {
            u8* stock;
            // Both limit reads are observable. The second hook may return a different value.
            if (balance > HOOK_VALUE(HOOK_LIMIT_ZENNY, HOOK_CAP(zenny, 9999999))) {
                g_SaveData.zenny = HOOK_VALUE(HOOK_LIMIT_ZENNY, HOOK_CAP(zenny, 9999999));
            }
            stock = &g_ItemCategoryCounts[g_ShopItemCategory][g_ShopStockIndex];
            *stock -= g_ShopItemCount;
            if (*stock == 0) {
                g_ItemCategoryIds[g_ShopItemCategory][g_ShopStockIndex] = 0;
                *stock = 0;
            }
        } else {
            s32 icon;
            Item_Add(g_ShopItemCategory, g_ShopItemId, g_ShopItemCount, 0);
            icon = Item_GetIcon(g_ShopItemCategory, g_ShopItemId) & BYTE_MASK;
            if (session_shop_offer_equip(g_ShopHasEquipment, g_ShopItemCategory != ITEM_CATEGORY_ITEM,
                                         icon == ITEM_TYPE_FISHING_LURE || icon == ITEM_TYPE_FISHING_ROD)) {
                g_MenuYesNoCursor = 1;
                g_MenuPhaseState += 1;
                return;
            }
        }
    }
    g_MenuPhaseState -= 2;
}

MATCH void Shop_BuyConfirm(void) {
    session_confirm_trade(0);
}

MATCH void Shop_SellConfirm(void) {
    session_confirm_trade(1);
}
