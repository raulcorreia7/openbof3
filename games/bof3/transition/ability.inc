#include "ability_session.h"

static Character* ability_owner(u8 index, u8 battle) {
    if (battle) return index < ARRAY_COUNT(g_Game.members) ? &g_Game.members[index].chr : NULL;
    return index < ARRAY_COUNT(g_SaveData.characters) ? &g_SaveData.characters[index] : NULL;
}

static u8* ability_slots(Character* record, unsigned panel) {
    if (!record && panel != PANEL_STOCK) return NULL;
    switch (panel) {
    case PANEL_ASSIST: return record->abilities.assist;
    case PANEL_ATTACK: return record->abilities.attack;
    case PANEL_SKILL: return record->abilities.skill;
    case PANEL_STOCK: return g_SaveData.ability_stock;
    default: return record->abilities.healing;
    }
}

static unsigned ability_capacity(unsigned panel) {
    return panel == PANEL_STOCK ? ARRAY_COUNT(g_SaveData.ability_stock) : CHARACTER_ABILITY_COUNT;
}

static unsigned ability_personal_panel(u8 id) {
    return session_ability_panel(g_Abilities[id].type & 3, 0);
}

MATCH u8* Char_GetAbilities(u8 character_index, u8 ability_id, u8 mode) {
    Character* record = ability_owner(character_index, mode);
    return ability_slots(record, ability_personal_panel(ability_id));
}

// This lookup takes a formation position. Counting instead receives a direct character index.
MATCH u8* Party_GetAbilities(u32 formation_index, u32 ability_type, u32 mode) {
    u8 index = (u8)formation_index;
    if (!(u8)mode) {
        const u8* order = g_SaveData.party.order[PARTY_ORDER_FIELD];
        if (index >= ARRAY_COUNT(g_SaveData.party.order[PARTY_ORDER_FIELD]) ||
            order[index] >= ARRAY_COUNT(g_CharSlot)) return NULL;
        index = g_CharSlot[order[index]];
    }
    return ability_slots(ability_owner(index, (u8)mode), session_ability_panel((u8)ability_type, 0));
}

MATCH u8 Party_CountAbilities(u8 character_index, u8 ability_type, u8 mode) {
    const unsigned panel = session_ability_panel(ability_type, 1);
    Character* record = panel == PANEL_STOCK ? NULL : ability_owner(character_index, mode);
    return (u8)session_ability_count(ability_slots(record, panel), ability_capacity(panel));
}

MATCH s32 Char_AbilityAdd(s32 ability_id, s32 character_index, s32 to_stock, s32 mode) {
    const u8 id = (u8)ability_id;
    unsigned panel = PANEL_STOCK;
    Character* record = NULL;
    if (!id) return 0;
    if (!(u8)to_stock) {
        record = ability_owner((u8)character_index, (u8)mode);
        panel = ability_personal_panel(id);
    }
    return session_ability_learn(ability_slots(record, panel), ability_capacity(panel), id, panel);
}

MATCH s32 Char_AbilityGetElement(s32 ability_id) {
    const unsigned flags = ((BattleSelectionType*)g_AbilityTraits)[(u8)ability_id].mask;
    return (s32)session_ability_element(flags & ELEM_ALL);
}

MATCH s32 Char_AbilityGetCost(u8 character_index, u8 ability_type, u8 mode) {
    Character* record;
    unsigned cost;
    int spirit, shaman;
    HOOK_FUNC(HOOK_FUNC_CHAR_ABILITY_GET_COST, s32, character_index, ability_type, mode);
    cost = ((Ability*)g_Abilities)[ability_type].cost;
    // Enemy slots have no character accessories. Keep their unmodified value hook.
    record = ability_owner(character_index, mode);
    if (!record) {
        return HOOK_VALUE(HOOK_AP_COST, (u8)cost, character_index, ability_type);
    }
    spirit = record->equip.accessories[0] == ACCESSORY_SPIRIT_RING || record->equip.accessories[1] == ACCESSORY_SPIRIT_RING;
    shaman = record->equip.accessories[0] == ACCESSORY_SHAMANS_RING || record->equip.accessories[1] == ACCESSORY_SHAMANS_RING;
    cost = session_ability_cost(cost, spirit, shaman);
    return HOOK_VALUE(HOOK_AP_COST, (u8)cost, character_index, ability_type);
}
