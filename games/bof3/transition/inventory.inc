#include "session_inventory.h"

MATCH bool Item_VitalHas(s32 item_id) {
    return session_item_key(g_SaveData.vital_item_ids, INV_VITAL_ITEM_SLOTS, (u8)item_id, KEY_HAS);
}

MATCH s32 Item_VitalAdd(u8 item_id) {
    if (!session_item_key(g_SaveData.vital_item_ids, INV_VITAL_ITEM_SLOTS, item_id, KEY_ADD)) return 0;
    (void)HOOK_EVENT(HOOK_KEY_ITEM_GAINED, item_id);
    return 1;
}

MATCH s32 Item_VitalRemove(s32 item_id) {
    return session_item_key(g_SaveData.vital_item_ids, INV_VITAL_ITEM_SLOTS, (u8)item_id, KEY_REMOVE);
}

static struct ItemRow inventory_row(u8 group) {
    if (group >= ITEM_CATEGORY_COUNT) return (struct ItemRow){0};
    return (struct ItemRow){g_ItemCategoryIds[group], g_ItemCategoryCounts[group], INV_SLOTS_PER_CATEGORY};
}

MATCH bool Item_Add(s32 category, u8 item_id, s32 amount, s32 unused) {
    HOOK_FUNC(HOOK_FUNC_ITEM_ADD, bool, category, item_id, amount);
    const u8 count = (u8)amount;
    if (!item_id || !count) return false;
    const u8 limit = (u8)HOOK_VALUE(HOOK_LIMIT_ITEM, HOOK_CAP(stack, ITEM_STACK_MAX));
    g_ScratchPad.cells.bytes[0] = 0;
    const u8 group = (u8)category;
    const struct ItemRow row = inventory_row(group);
    Psx_VitalItemAddOrContinue(group == ITEM_CATEGORY_VITAL, row.quantities, item_id, &g_ScratchPad.cells.bytes[0],
                               Item_VitalHas, Item_VitalAdd);
    if (!row.ids) return false;
    const unsigned result = session_item_add(row, item_id, count, limit);
    if (result == ITEM_REJECTED) return false;
    if (result == ITEM_INSERTED) g_ScratchPad.cells.bytes[0] = 1;
    (void)HOOK_EVENT(HOOK_ITEM_GAINED, group, item_id, count);
    return true;
}

MATCH u8 Item_Remove(s32 category, u8 item_id, s32 count, s32 unused) {
    HOOK_FUNC(HOOK_FUNC_ITEM_REMOVE, u8, category, item_id, count);
    const u8 amount = (u8)count;
    if (!item_id || !amount) return false;
    const u8 group = (u8)category;
    const struct ItemRow row = inventory_row(group);
    Psx_VitalItemRemoveOrContinue(group == ITEM_CATEGORY_VITAL, row.quantities, item_id, Item_VitalRemove);
    if (!row.ids || !session_item_remove(row, item_id, amount)) return false;
    (void)HOOK_EVENT(HOOK_ITEM_REMOVED, group, item_id, amount);
    return true;
}

MATCH s32 Item_Count(u8 category, s32 item, u8 mode) {
    const u8 id = (u8)item;
    if (!mode) {
        const struct ItemRow row = inventory_row(category);
        Psx_VitalItemCountOrContinue(category == ITEM_CATEGORY_VITAL, row.quantities, id, Item_VitalHas);
        return row.ids ? (s32)session_item_count(row, id) : 0;
    }
    unsigned group;
    switch (category) {
    case ITEM_CATEGORY_WEAPON:
        group = GEAR_WEAPONS;
        break;
    case ITEM_CATEGORY_ARMOR:
        group = GEAR_ARMOR;
        break;
    case ITEM_CATEGORY_ACCESSORY:
        group = GEAR_ACCESSORIES;
        break;
    default:
        return 0;
    }
    struct WornGear active[CHAR_INDEX_COUNT];
    unsigned count = 0;
    unsigned i;
    for (i = 0; i < CHAR_INDEX_COUNT; ++i) {
        const Character* member = &g_SaveData.characters[i];
        if (!(member->party_flags & 1)) continue;
        const Equipment* gear = &member->equip;
        active[count++] = (struct WornGear){
            gear->weapon, {gear->shield, gear->helmet, gear->armor}, {gear->accessories[0], gear->accessories[1]}};
    }
    const struct FishingGear fishing = {g_SaveData.fishing_equipment.rod_id, g_SaveData.fishing_equipment.lure_id,
                                        g_SaveData.fishing_equipment.lure_count};
    return (u8)session_item_equipped(active, count, group, id, fishing);
}

MATCH u8 Item_CountHeld(u32 category) {
    const u8 group = (u8)category;
    if (group >= ITEM_CATEGORY_COUNT || !g_ItemCategoryIds[group]) return 0;
    const unsigned size = group < ITEM_STANDARD_CATEGORY_COUNT ? INV_SLOTS_PER_CATEGORY : INV_VITAL_ITEM_SLOTS;
    return (u8)session_item_held(g_ItemCategoryIds[group], size);
}
