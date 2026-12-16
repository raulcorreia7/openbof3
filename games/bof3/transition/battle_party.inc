#include "session_formation.h"

MATCH void Game_BattleStartEncounter(s32 origin_x, s32 origin_y, s32 scroll_mode) {
    const unsigned encounter = scroll_mode & BYTE_MASK;
    unsigned index;
    (void)HOOK_EVENT(HOOK_BATTLE_BEFORE, encounter);
    if (encounter >= BATTLE_ENC_COUNT) return;
    const unsigned direction = s_BattleEncounters[encounter].scroll_dir;
    if (direction >= CAMERA_DIR_COUNT) return;
    g_EncounterOriginX = origin_x;
    g_EncounterOriginY = origin_y;
    g_Battle.scroll_dir = (u8)direction;
    session_battle_lineup(encounter, (struct FormationPoint){origin_x, origin_y});
    for (index = 0; index < g_Game.party_size; ++index) {
        if (index >= PARTY_SLOT_COUNT) return;
        g_GameState = &g_Game.members[index];
        SELF_SET(g_GameState);
        const unsigned character = g_GameState->chr.character_id;
        unsigned slot = 0;
        while (slot < PARTY_SLOT_COUNT && g_PartyBattleOrder[slot] != character) ++slot;
        const unsigned count = g_Game.party_size;
        const unsigned row = (count - 1) * (count - 1) + g_SaveData.party.formation;
        if (slot >= PARTY_SLOT_COUNT || row >= FORMATION_COUNT) return;
        const Offset2 off = g_FormationPartyOffsets[row * PARTY_SLOT_COUNT + slot];
        struct FormationPoint pos;
        if (!session_battle_position(character, slot, (struct FormationPoint){off.x, off.y}, g_Battle.scroll_dir, &pos))
            return;
        SELF(Actor)->pos.x.fixed = pos.x;
        SELF(Actor)->pos.y.fixed = pos.y;
        COORD_INT(SELF(Actor)->pos.z) = Area_HeightRead(pos.x, pos.y);
        g_AreaEncounterPlacement.party[slot].x.fixed = SELF(Actor)->pos.x.fixed;
        g_AreaEncounterPlacement.party[slot].y.fixed = SELF(Actor)->pos.y.fixed;
        SELF(Actor)->scale_flag = 0;
        SELF(Actor)->direction = s_BattleScrollFacings[g_Battle.scroll_dir];
        Script_Request(SELF(Actor)->direction);
    }
}
