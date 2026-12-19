#include "session_world.h"

static int stage_world_entry(void) {
    // The route provider may have moved the leader after the initial input poll.
    if ((Area_CellGetCode(COORD_INT(SELF(Actor)->pos.x), COORD_INT(SELF(Actor)->pos.y)) & BYTE_MASK) != 0xA0) return 1;
    const WorldMapPoint* points = WorldMap_GetPoints();
    const Actor* actor = SELF(Actor);
    const struct MapLandmark entry = session_map_landmark(g_GameArea.area_id, (const unsigned char*)points,
                                                         COORD_INT(actor->pos.x), COORD_INT(actor->pos.y));
    if (!entry.found) return 0;
    g_GameEntryPosX = TO_COORD(14) + COORD_HALF;
    g_GameEntryPosY = TO_COORD(65);
    g_GameEntryAreaId = (u16)entry.area;
    g_GameEntryFacing = (u8)entry.selector;
    return 1;
}

MATCH void Game_SetEntryFromWorldMapPoint(void) {
    (void)stage_world_entry();
}

MATCH bool Game_WorldMapRequest(void) {
    const s32 cell = Area_CellGetCode(COORD_INT(SELF(Actor)->pos.x), COORD_INT(SELF(Actor)->pos.y));
    const u8 flags = g_GameRequestFlags;
    const u16 pressed = g_PadStates[0].pressed;
    switch (session_map_action(flags & AREA_LOAD_FLAG_WORLD_MAP, pressed & g_InputMasks[WORLD_INPUT_ENTER],
                               pressed & PADselect, pressed & PADstart, pressed & g_InputMasks[WORLD_INPUT_LOCATION_GUIDE],
                               cell, g_AreaWalkFlags & AREA_WALK_TRANSITION)) {
    case MAP_ENTER:
        if (!(flags & AREA_LOAD_FLAG_NO_ACTOR_SCRIPT)) Actor_RequestRoute(SELF(Actor)->direction);
        if (!stage_world_entry()) return 0;
        (void)HOOK_EVENT(HOOK_WORLD_MAP_ENTER, g_GameEntryAreaId, g_GameAreaId);
        g_AreaWalkFlags &= ~AREA_WALK_TRANSITION;
        break;
    case MAP_SPOT:
        g_SaveData.scene_event.mode = 0x37;
        ACTOR_CLEAR_STEP();
        return 1;
    case MAP_BANNER:
        g_WorldBannerState = (u8)session_map_banner(g_WorldBannerState);
        return 0;
    case MAP_CAMP:
        if (!(Game_TryWorldMapExit(cell) & BYTE_MASK)) return 0;
        if (!(g_GameRequestFlags & AREA_LOAD_FLAG_NO_ACTOR_SCRIPT)) Actor_RequestRoute(SELF(Actor)->direction);
        g_SaveData.return_point.x = SELF(Actor)->pos.x.fixed;
        g_SaveData.return_point.y = SELF(Actor)->pos.y.fixed;
        g_AreaWalkFlags &= ~AREA_WALK_TRANSITION;
        g_SaveData.return_point.area_id = g_GameAreaId;
        ++g_SaveData.return_point.pending;
        break;
    case MAP_GUIDE:
        g_SaveData.scene_event.mode = 0x1B;
        if (!(flags & AREA_LOAD_FLAG_NO_ACTOR_SCRIPT)) Actor_RequestRoute(SELF(Actor)->direction);
        ACTOR_CLEAR_STEP();
        return 1;
    default:
        return 0;
    }
    // A hook can replace the entry point, so read it after the callback.
    Game_RequestAreaChange(g_GameEntryAreaId, g_GameEntryPosX, g_GameEntryPosY, g_GameEntryFacing);
    return 1;
}

MATCH bool Game_TryWorldMapExit(s32 unused) {
    (void)unused;
    const unsigned route = session_camp_route(g_Game.flags & 0x4000, (g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK) == 0xC,
                                             LOHU(g_GameAreaId) == AREA_ID_DESERT_OF_DEATH_MAP, g_AreaSceneScriptActive != 0);
    if (route == CAMP_BLOCKED) return 0;
    if (route == CAMP_REGION) {
        if (Game_IsWorldMapExitBlockedCell(COORD_INT(g_Game.members[0].pos.x), COORD_INT(g_Game.members[0].pos.y)) ||
            (g_Game.walk_flags & AREA_WALK_TRANSITION)) return 0;
        unsigned i;
        for (i = 0; i < WORLD_MAP_DESTINATION_COUNT; ++i) {
            if ((u16)g_GameAreaId != g_WorldMapDestinations[i].area_id) continue;
            g_GameEntryFacing = 4;
            g_GameEntryAreaId = g_WorldMapDestinations[i].map_id;
            g_GameEntryPosX = (s32)((u32)g_WorldMapDestinations[i].pos.x << 16);
            g_GameEntryPosY = (s32)((u32)g_WorldMapDestinations[i].pos.y << 16);
            return 1;
        }
        return 0;
    }
    const unsigned row = route == CAMP_DESERT_EVENT ? 0 : 3;
    g_GameEntryAreaId = s_AreaScenePositions[row];
    g_GameEntryPosX = s_AreaScenePositions[row + 1] << 16;
    g_GameEntryFacing = 4;
    g_GameEntryPosY = s_AreaScenePositions[row + 2] << 16;
    return 1;
}
