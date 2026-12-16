#include "session_cedar.h"

static CedarUpdate cedar_read(enum CedarStage stage, int complete) {
    const CedarInput input = {stage,    g_ScenarioState.sub_step, g_ScriptVars[0],   g_ScriptVars[1], g_ScriptVars[2],
                              complete, WINDOW_EFFECT_IDLE(),     g_AreaCameraMoving};
    return session_cedar(input);
}

static void cedar_enter(enum CedarStage stage) {
    int complete = 0;
    if (stage == CEDAR_ENTER_WOODS) complete = SYS_TestFlag(g_SceneFlags, 0);
    if (stage == CEDAR_ENTER_CABIN && (g_ScriptVars[2] == 0 || g_ScriptVars[2] == 7))
        complete = SYS_TestFlag(g_SceneFlags, 1);
    const CedarUpdate update = cedar_read(stage, complete);
    if (update.cue == CEDAR_BEGIN) {
        g_AreaDrawFlags = 0;
        Game_SetScriptActive();
        g_ScenarioState.sub_step = update.phase;
        g_ScenarioState.step = 1;
    }
    if (update.cue == CEDAR_SHOW || update.cue == CEDAR_REVEAL) g_AreaDrawFlags = AREA_DRAW_ALL_FLAGS;
    if (update.cue == CEDAR_BEAM) {
        const u8 slot = Actor_FindFreeSpawned();
        g_ScratchPad.cells.bytes[0] = slot;
        if (slot < ACTOR_SLOT_COUNT) {
            g_SpawnedActors[slot].header.flags = ACTOR_FLAG_IN_USE;
            g_SpawnedActors[slot].type = 0x12;
        }
    }
    if (update.cue == CEDAR_SHOW || update.cue == CEDAR_BEAM) g_ScenarioState.step = 2;
    if (update.cue == CEDAR_REVISIT) {
        g_ScenarioState.step = 7;
        g_GameFlags |= 2;
    }
    if (update.cue == CEDAR_WORLD) {
        SCRIPT_VARS_CLEAR_ALL();
        g_ScenarioState.step = 0;
        g_ScenarioState.sub_step = 0;
        g_ScenarioState.timer = 0;
    }
}

MATCH void Scene_RunWoodsArrival(void) {
    const CedarUpdate update = cedar_read(CEDAR_ARRIVAL, 0);
    if (update.cue == CEDAR_PAN) {
        g_AreaDrawFlags = AREA_DRAW_ALL_FLAGS;
        Area_ScrollStartRoute(0);
        g_ScenarioState.sub_step = update.phase;
    }
    if (update.cue == CEDAR_TREE || update.cue == CEDAR_HOME) {
        if (update.cue == CEDAR_HOME) {
            SYS_SetFlag(g_SceneFlags, 0);
            g_ScriptVars[0] = update.request;
            g_ScenarioState.step = 0;
        }
        g_ScriptVars[1] = update.route;
        g_ScriptVars[2] = update.signal;
        g_ScenarioState.sub_step = update.phase;
        Game_RequestAreaChange(update.cue == CEDAR_TREE ? AREA_ID_CEDAR_WOODS_BEFORE_NUE
                                                        : AREA_ID_CEDAR_WOODS_HOUSE_BEFORE_NUE,
                               TO_COORD(update.x), TO_COORD(update.y), FACING_RIGHT);
    }
}

MATCH void Scene_RunWakingCabin(void) {
    const CedarUpdate update = cedar_read(CEDAR_WAKING, 0);
    switch (update.cue) {
    case CEDAR_BEDSIDE:
    case CEDAR_DOORWAY:
    case CEDAR_DREAM:
    case CEDAR_MORNING:
    case CEDAR_OUTSIDE:
        g_ScriptVars[1] = update.route;
        g_ScriptVars[2] = update.signal;
        g_ScenarioState.sub_step = update.phase;
        if (update.cue == CEDAR_DOORWAY) {
            SND_SeqStop(0, 0);
            SND_BGMPlay(14, BGM_CUE_LEVEL_DEFAULT, BGM_CUE_SHAPE_DEFAULT);
            g_GameFlags |= 0x80;
        }
        if (update.cue == CEDAR_DREAM) SND_SeqStop(0, 1);
        if (update.cue == CEDAR_OUTSIDE) g_GameFlags ^= 0x80;
        Game_RequestAreaChange(AREA_ID_CEDAR_WOODS_HOUSE_BEFORE_NUE, TO_COORD(update.x), TO_COORD(update.y),
                               update.cue == CEDAR_OUTSIDE ? AREA_ENTRY_MAP_LOADING | FACING_DOWN : FACING_RIGHT);
        return;
    case CEDAR_FLASH:
        UI_ModeSet(UI_MODE_LONG_WHITE_OUT);
        SND_SEPlay(EMI_SE_ID(SND_BANK_AREA, 1));
        break;
    case CEDAR_FADE: {
        UI_ModeSet(UI_MODE_LONG_WHITE_IN);
        // UI work can replace the scratch slot. Only its current value is authoritative.
        const u8 slot = g_ScratchPad.cells.bytes[0];
        if (slot < ACTOR_SLOT_COUNT) g_SpawnedActors[slot].header.flags = 0;
        break;
    }
    case CEDAR_CONTROL:
        SYS_SetFlag(g_SceneFlags, 1);
        Game_ClearScriptActive();
        g_GameFlags |= 0x60;
        SCRIPT_VARS_CLEAR_ALL();
        SCENARIO_RETURN_TO_START();
        return;
    default:
        g_ScriptVars[0] = update.request;
        break;
    }
    g_ScenarioState.sub_step = update.phase;
}

static void cedar_enter_woods(void) {
    if (g_GameAreaId == AREA_ID_CEDAR_WOODS_BEFORE_NUE) cedar_enter(CEDAR_ENTER_WOODS);
    if (g_GameAreaId == AREA_ID_CEDAR_WOODS_HOUSE_BEFORE_NUE) cedar_enter(CEDAR_ENTER_CABIN);
}

static void cedar_enter_map(void) {
    if (g_GameAreaId == AREA_ID_YRAAL_WORLD_MAP_BEFORE_NUE || g_GameAreaId == AREA_ID_YRAAL_WORLD_MAP)
        cedar_enter(CEDAR_ENTER_MAP);
}
