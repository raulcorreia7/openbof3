#include "vitals.h"

MATCH void Party_SetFieldFlagsByStatus(void) {
    const u16 status = g_SaveData.characters[g_Game.current->character_index].status;
    if (status & STATUS_POISONED) g_Game.current->u.field.flags = (u8)session_field_tick(1, 0, 1).remaining;
    if (status & STATUS_CONFUSED) g_Game.current->u.field.countdown = (u8)session_field_tick(0, 0, 1).remaining;
}

// Imported counters decrement before testing. An active zero wraps to 255.
static struct FieldTick field_countdown(int poison, u8 remaining) {
    return session_field_tick(poison, remaining ? remaining : BYTE_MASK + 1u, 0);
}

MATCH void Party_TickConfusion(void) {
    Character* record = &g_SaveData.characters[g_Game.current->character_index];
    if (record->status & STATUS_CONFUSED) {
        const struct FieldTick tick = field_countdown(0, g_Game.current->u.field.countdown);
        g_Game.current->u.field.countdown = (u8)tick.remaining;
        if (tick.expired) record->status = (u16)session_vital_clear(record->status, STATUS_CONFUSED);
    }
}

static int field_member_poisoned(u8 id) {
    if (id >= ARRAY_COUNT(g_CharSlot)) return 0;
    const u8 slot = g_CharSlot[id];
    return slot < ARRAY_COUNT(g_SaveData.characters) && (g_SaveData.characters[slot].status & STATUS_POISONED);
}

static int party_poisoned(u8 total) {
    unsigned i;
    if (!(g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP))
        return g_SaveData.characters[g_Game.current->character_index].status & STATUS_POISONED;
    for (i = 0; i < total; ++i) {
        const u8 id = g_SaveData.party.order[PARTY_ORDER_FIELD][i];
        if (field_member_poisoned(id)) return 1;
    }
    return 0;
}

static void field_poison_effect(void) {
    const u8 slot = (u8)Actor_FindFreeSpawned();
    if (slot != GAME_NONE && slot < ARRAY_COUNT(g_SpawnedActors)) {
        SpawnedActor* effect = &g_SpawnedActors[slot];
        Actor* actor = SELF(Actor);
        effect->header.flags = ACTOR_FLAG_IN_USE;
        effect->type = 0x41;
        effect->direction = actor->direction;
        COORD_INT(effect->pos.x) = actor->screen_x;
        COORD_INT(effect->pos.y) = actor->screen_y;
        effect->clut_select = 0;
        effect->area_slot = 1;
        effect->link = actor->vars[2];
    }
}

MATCH void Party_TickPoison(void) {
    const u8 total = Party_CountOrder(PARTY_ORDER_FIELD);
    struct FieldTick tick;
    unsigned i;
    int damaged = 0;
    if (!party_poisoned(total)) return;
    tick = field_countdown(1, g_Game.current->u.field.flags);
    g_Game.current->u.field.flags = (u8)tick.remaining;
    if (!tick.expired) return;
    Party_FlashDamage(PARTY_DAMAGE_COLOR_PURPLE);
    // Re-read map mode and each party slot after the flash. Apply all losses before spawning one effect.
    if (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) {
        for (i = 0; i < total; ++i) {
            const u8 id = g_SaveData.party.order[PARTY_ORDER_FIELD][i];
            if (field_member_poisoned(id) &&
                (Char_HPLose(tick.damage, id) & HALF_MASK)) damaged = 1;
        }
    } else {
        damaged = Char_HPLose(tick.damage, g_Game.current->chr.character_id) & HALF_MASK;
    }
    if (damaged) field_poison_effect();
}

static void recover_from_gear(s32 group, s32 category, s32 item) {
    const u8 copies = (u8)Char_CountEquipped(g_Game.current->character_index, group, item);
    const s32 amount = session_field_regeneration(group == EQUIP_GROUP_ARMOR, item, copies);
    if (amount) {
        Char_HPAdd(HOOK_VALUE(HOOK_EQUIP_REGEN, amount, g_Game.current->chr.character_id, category, item),
                   g_Game.current->chr.character_id);
    }
}

MATCH void Party_RegenHPByEquipment(void) {
    recover_from_gear(EQUIP_GROUP_ACCESSORY, ITEM_CATEGORY_ACCESSORY, ACCESSORY_CUPIDS_LYRE);
    recover_from_gear(EQUIP_GROUP_ACCESSORY, ITEM_CATEGORY_ACCESSORY, ACCESSORY_IVORY_CHARM);
    recover_from_gear(EQUIP_GROUP_ARMOR, ITEM_CATEGORY_ARMOR, ARMOR_LIFE_ARMOR);
}

static int touches_hazard(unsigned row) {
    // The imported damage cell codes form a continuous range starting at 0x80.
    if (row >= PARTY_FLOOR_DAMAGE_COUNT) return 0;
    Actor* actor = SELF(Actor);
    return Game_TestMapCells(actor->pos.x.fixed, actor->pos.y.fixed, actor->voice_flags.scene_flag, 0x80 + row, 0) &
           BYTE_MASK;
}

MATCH void Party_FloorDamageApply(u8 row) {
    if (row >= PARTY_FLOOR_DAMAGE_COUNT) return;
    const FloorDamage base = g_PartyFloorDamages.damages[row];
    const struct FloorEffect effect =
        session_floor_damage(row, (struct FloorEffect){base.hp_loss, base.ap_loss, base.status});
    Char_HPLose(HOOK_VALUE(HOOK_FLOOR_DAMAGE, effect.hp, g_Game.current->chr.character_id),
                g_Game.current->chr.character_id);
    Char_APSpend(effect.ap, g_Game.current->chr.character_id);
    if (effect.status & STATUS_POISONED) g_Game.current->u.field.flags = (u8)session_field_tick(1, 0, 1).remaining;
    if (effect.status & STATUS_CONFUSED) g_Game.current->u.field.countdown = (u8)session_field_tick(0, 0, 1).remaining;

    const unsigned slot = g_GameState->character_index;
    if (slot >= ARRAY_COUNT(g_SaveData.characters)) return;
    Character* record = &g_SaveData.characters[slot];
    if (session_vital_low_hp(VITAL_SPEND, record->hp, record->stats.max_hp)) {
        record->status |= STATUS_LOW_HP;
        g_GameState->chr.status |= STATUS_LOW_HP;
    }
    record->status |= (u16)effect.status;
    if ((u8)Char_CountEquipped(slot, EQUIP_GROUP_ACCESSORY, ACCESSORY_BALANCE_RING)) {
        const unsigned target = g_GameState->character_index;
        if (target >= ARRAY_COUNT(g_SaveData.characters)) return;
        g_SaveData.characters[target].status &= ~STATUS_CONFUSED;
        g_GameState->u.field.countdown = 0;
    }
}

MATCH void Party_FloorDamageUpdate(void) {
    const unsigned row = session_hazard(g_Game.flags & 0x400, PARTY_FLOOR_DAMAGE_COUNT, touches_hazard);
    if (row >= PARTY_FLOOR_DAMAGE_COUNT) return;
    Party_FloorDamageApply((u8)row);
    Party_FlashDamage(g_PartyFloorDamageColors.colors[row]);
}
