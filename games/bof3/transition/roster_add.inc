#include "roster.h"

MATCH s32 Party_MemberAdd(u8 character_id) {
    if (character_id >= CHAR_ID_SLOT_COUNT || g_PartySize > PARTY_SLOT_COUNT) return 0;
    // Lock the record even when no replacement exists. Several field IDs
    // can resolve to the same character record.
    g_SaveData.characters[g_CharSlot[character_id]].party_flags |= 3;
    u8 locked[PARTY_SLOT_COUNT] = {0};
    unsigned i;
    for (i = 0; i < g_PartySize; ++i) {
        const u8 id = g_PartyOrders[PARTY_ORDER_FIELD][i];
        locked[i] = id >= CHAR_ID_SLOT_COUNT || (g_SaveData.characters[g_CharSlot[id]].party_flags & 2);
    }
    const struct RosterOrders rows = {g_PartyOrders[PARTY_ORDER_FIELD], g_PartyOrders[PARTY_ORDER_BATTLE],
                                      PARTY_SLOT_COUNT, g_PartySize, GAME_NONE};
    const unsigned placement = roster_add(rows, character_id, locked);
    if (placement == ROSTER_APPENDED) ++g_PartySize;
    return placement != ROSTER_FULL;
}
