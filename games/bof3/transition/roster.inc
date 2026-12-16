#include "session_pace.h"
#include "roster.h"

static struct RosterOrders roster_orders(void) {
    return (struct RosterOrders){g_PartyOrders[PARTY_ORDER_FIELD], g_PartyOrders[PARTY_ORDER_BATTLE], PARTY_SLOT_COUNT,
                                 g_PartySize, GAME_NONE};
}

MATCH u8 Party_CountOrder(u8 order) {
    if (order >= PARTY_ORDER_COUNT) return 0;
    return (u8)roster_count(g_PartyOrders[order], PARTY_SLOT_COUNT, GAME_NONE);
}

MATCH bool Party_CanSwitchLeader(void) {
    if (g_PartySize > PARTY_SLOT_COUNT) return false;
    struct RosterFollower followers[PARTY_SLOT_COUNT];
    unsigned i;
    for (i = 1; i < g_PartySize; ++i) {
        followers[i - 1] = (struct RosterFollower){g_Game.members[i].header.mode, g_Game.members[i].header.step};
    }
    // The final table byte is padding, not a permitted actor step.
    return roster_switch((g_Game.flags | g_Game.walk_flags) & AREA_WALK_BUSY_ALL, followers,
                         g_PartySize ? g_PartySize - 1u : 0u, s_MenuBattlerTypes, MENU_BATTLER_TYPE_COUNT - 1u);
}

MATCH s32 Party_MemberJoin(s32 char_id) {
    Char_ClearBattleAbilityCursors();
    const u8 id = (u8)char_id;
    if (id >= CHAR_ID_SLOT_COUNT) return 1;
    g_SaveData.characters[g_CharSlot[id]].party_flags |= PARTY_FLAG_JOINED;
    if (roster_add(roster_orders(), id, 0) != ROSTER_APPENDED) {
        g_GameRequest = GAME_REQUEST_SHOP;
        return 1;
    }
    g_Game.members[g_PartySize].header.flags = PARTY_MEMBER_FLAG_OCCUPIED;
    Party_BattlersClearState(g_PartySize);
    SELF_SET(&g_Game.members[g_PartySize]);
    SELF(Actor)->active_flags = 1;
    Party_MemberLoadSprite(id, g_PartySize);
    g_Game.members[g_PartySize].chr = g_SaveData.characters[g_CharSlot[id]];
    SELF(Actor)->vars[2] = g_PartySize;
    SELF(Actor)->script_record = GAME_NONE;
    g_Game.members[g_PartySize].character_index = g_CharSlot[id];
    ++g_PartySize;
    (void)HOOK_EVENT(HOOK_PARTY_JOIN, g_CharSlot[id]);
    return 0;
}

static void roster_select(unsigned slot) {
    SELF_SET(&g_Game.members[slot]);
}

static void roster_move(unsigned slot) {
    g_Game.members[slot] = g_Game.members[slot + 1];
    if (!slot) session_threshold_set((u16)g_Game.members[0].u.turn.action_flags.value);
    SELF(Actor)->vars[2] = (u8)slot;
    SELF(Actor)->sheet_row = (u8)(slot * 0x50);
    SELF(Actor)->clut_select = (u8)(slot + 0x78);
    SELF(Actor)->script_record = GAME_NONE;
    const u8 id = g_Game.members[slot].chr.character_id;
    if (id < CHAR_ID_SLOT_COUNT) g_Game.members[slot].character_index = g_CharSlot[id];
}

MATCH void Party_MemberRemove(s32 character_id) {
    Char_ClearBattleAbilityCursors();
    const u8 id = (u8)character_id;
    if (id >= CHAR_ID_SLOT_COUNT || !roster_remove(roster_orders(), id, roster_select, roster_move)) return;
    g_Game.members[g_PartySize - 1].header.flags = 0;
    Party_BattlersClearState(g_PartySize - 1);
    const unsigned formation = roster_formation(g_PartySize - 1u, g_SaveData.party.formation);
    if (formation <= BYTE_MASK) g_SaveData.party.formation = (u8)formation;
    --g_PartySize;
    (void)HOOK_EVENT(HOOK_PARTY_LEAVE, g_CharSlot[id]);
}
