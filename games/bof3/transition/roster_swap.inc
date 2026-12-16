#include "roster.h"

static struct RosterRow roster_row(const PartyMember* row) {
    return (struct RosterRow){
        row->chr.character_id,
        {row->facing, row->draw_layer, row->status.field.flags.unsigned_value,
         row->pos.x.fixed, row->pos.y.fixed, row->pos.z.fixed},
        {{row->vars[0], row->vars[1], row->vars[2]}, row->u.turn.command.type, row->u.turn.command.target}
    };
}

static void roster_write_row(PartyMember* row, const struct RosterRow* value) {
    unsigned i;
    row->chr.character_id = value->character;
    row->facing = value->placement.facing;
    row->draw_layer = value->placement.layer;
    row->status.field.flags.unsigned_value = value->placement.flags;
    row->pos.x.fixed = value->placement.x;
    row->pos.y.fixed = value->placement.y;
    row->pos.z.fixed = value->placement.z;
    for (i = 0; i < ARRAY_COUNT(value->command.vars); ++i) row->vars[i] = value->command.vars[i];
    row->u.turn.command.type = value->command.type;
    row->u.turn.command.target = value->command.target;
    row->script_record = GAME_NONE;
}

MATCH void Party_BattlersSwapRows(s32 slot_a, s32 slot_b, s32 skip_state) {
    const u8 a = (u8)slot_a, b = (u8)slot_b;
    if (a >= PARTY_SLOT_COUNT || b >= PARTY_SLOT_COUNT) return;
    struct RosterRow first = roster_row(&g_Game.members[a]);
    struct RosterRow second = roster_row(&g_Game.members[b]);
    roster_exchange(&first, &second, (u8)skip_state);
    roster_write_row(&g_Game.members[a], &first);
    roster_write_row(&g_Game.members[b], &second);
}

static void roster_reload(u8 slot) {
    g_GameState = &g_Game.members[slot];
    SELF_SET(g_GameState);
    if (g_GameState->chr.character_id >= CHAR_ID_SLOT_COUNT) return;
    Party_MemberLoadSprite(g_GameState->chr.character_id, slot);
    // Sprite loading can yield. Resolve the saved record again from the active
    // member, then use its restored identity to select the final character slot.
    if (g_GameState->chr.character_id >= CHAR_ID_SLOT_COUNT) return;
    g_GameState->chr = g_SaveData.characters[g_CharSlot[g_GameState->chr.character_id]];
    if (g_GameState->chr.character_id < CHAR_ID_SLOT_COUNT)
        g_GameState->character_index = g_CharSlot[g_GameState->chr.character_id];
}

MATCH void Party_MemberSwap(u32 slot_a, u32 slot_b, u32 skip_state) {
    const u8 a = (u8)slot_a, b = (u8)slot_b;
    if (a >= PARTY_SLOT_COUNT || b >= PARTY_SLOT_COUNT) return;
    Party_BattlersSwapRows(a, b, (u8)skip_state);
    roster_reload(a);
    roster_reload(b);
}

static unsigned roster_draw(void) {
    unsigned sample;
    do {
        sample = RANDOM_MASK(0x7F);
    } while (sample > 100);
    return sample;
}

static unsigned roster_chance(unsigned slot) {
    const u8 id = g_PartyOrders[PARTY_ORDER_FIELD][slot];
    return id < CHAR_ID_SLOT_COUNT ? g_SaveData.characters[g_CharSlot[id]].stats.surprise_chance : 0;
}

static void roster_marker(unsigned slot) {
    const u8 id = Actor_FindFreeSpawned();
    const PartyMember* row = &g_Game.members[slot];
    if (id >= ARRAY_COUNT(g_SpawnedActors) || row->chr.character_id >= ARRAY_COUNT(roster_offsets)) return;
    SpawnedActor* marker = &g_SpawnedActors[id];
    marker->header.flags = 1;
    marker->type = 6;
    marker->area_slot = 1;
    marker->screen_x = row->screen_x.signed_value;
    marker->screen_y = row->screen_y.signed_value;
    marker->vx = roster_offsets[row->chr.character_id].x;
    marker->selection = roster_offsets[row->chr.character_id].y;
    g_Game.members[0].param.vars = id;
}

MATCH void Party_RollPreemptiveBattle(void) {
    g_Game.members[0].param.vars = GAME_NONE;
    const unsigned active = g_Game.party_size <= PARTY_SLOT_COUNT ? g_Game.party_size : PARTY_SLOT_COUNT;
    g_Battle.outcome.surprise = (u8)roster_initiative(active, roster_draw, roster_chance, roster_marker);
}
