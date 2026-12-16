#include "session_whelp.h"

static unsigned whelp_roll(void) {
    return RANDOM_MOD(3);
}

static int whelp_ready(void) {
    return EMI_IsReady();
}

static void whelp_spawn(void) {
    const u8 slot = Actor_FindFreeSpawned();
    g_ScratchPad.cells.bytes[0] = slot;
    if (slot == GAME_NONE) return;
    g_SpawnedActors[slot].header.flags = ACTOR_FLAG_IN_USE;
    g_SpawnedActors[slot].type = 30;
    g_SpawnedActors[slot].pos.x.fixed = g_Game.members[0].pos.x.fixed;
    g_SpawnedActors[slot].pos.y.fixed = g_Game.members[0].pos.y.fixed;
    g_SpawnedActors[slot].pos.z.fixed = TO_COORD(Area_HeightSample(
        g_SpawnedActors[slot].pos.x.fixed, g_SpawnedActors[slot].pos.y.fixed));
    g_SpawnedActors[slot].draw_layer = 0;
}

static void whelp_dispatch(int escape) {
    const unsigned phase = g_ScenarioState.sub_step;
    const unsigned index = phase == 14 ? g_ScenarioState.timer : g_FrameCount;
    const unsigned room = escape && !phase && g_GameArea.cell_type < sizeof(g_SceneWhelpRoomSteps)
                            ? g_SceneWhelpRoomSteps[g_GameArea.cell_type] : 0;
    const WhelpDispatch input = {
        phase, g_ScenarioState.timer, g_ScriptVars[2], g_ScriptVarsReq.byte, g_FrameCount, room,
        escape ? WHELP_ESCAPE : WHELP_AWAKENING, D_80145E91[0] == 2, WINDOW_EFFECT_IDLE(), (s8)g_SceneQuakeOffsets[index % sizeof(g_SceneQuakeOffsets)],
        whelp_roll, whelp_ready
    };
    const WhelpUpdate update = session_whelp(input);
    if (update.signal) g_ScriptVars[3] = update.signal;
    g_ScriptVars[2] = update.strength;
    if (update.focus) COORD_INT(g_AreaFocus.z) += update.focus;
    if (update.begin) {
        unsigned flag;
        g_GameFlags |= 0x80u;
        for (flag = 0; flag < 4; ++flag) SYS_SetFlag(g_SceneFlags, flag);
    }
    if (update.height) g_AreaCameraOffsetZ = update.height;
    if (update.reset_camera) {
        g_AreaCameraRefreshCount = 2;
        g_AreaCameraOffsetZ = 0;
    }
    if (update.spawn) whelp_spawn();
    if (update.white_out) UI_ModeSet(UI_MODE_WHITE_OUT);
    if (update.hide) g_AreaDrawFlags = 0;
    if (update.stream) SND_XAStreamNoop(0, 1);
    if (update.enter) {
        SYS_SetFlag(g_SceneFlags, 4);
        Game_RequestAreaChange(AREA_ID_DAUNA_MINE_WHELP, TO_COORD(99), TO_COORD(17), FACING_RIGHT);
        g_GameRequestType = UI_MODE_WHITE_IN;
        g_GameEntryMode = GAME_NONE;
    }
    if (update.music) SND_BGMPlay(3, 105, BGM_CUE_SHAPE_DEFAULT);
    if (update.shake) {
        const s32 delta = update.shake * 2048;
        g_Actors[2].pos.x.fixed += delta;
        g_Actors[2].pos.y.fixed -= delta;
    }
    if (update.battle) {
        Game_BattleStartEncounter(g_Game.members[0].pos.x.fixed, g_Game.members[0].pos.y.fixed, update.battle);
        Game_BattleStartScripted(update.battle);
        if (!escape) SYS_SetFlag(g_SceneFlags, 5);
    }
    if (update.party && escape) {
        Game_SetScriptActive();
        Scene_SetupParty(update.party);
        SYS_SetFlag(g_SceneFlags, update.party + 4);
    }
    if (update.leave) {
        Game_RequestAreaChange(AREA_ID_TITLE_INTRO, TO_COORD(4), TO_COORD(36), FACING_UP);
        g_GamePrevSelection = 4;
        g_ScenarioState.step = 0;
    }
    if (update.resume || (update.party && !escape)) {
        if (!escape || phase == 13) ++g_ScriptVarsReq.byte;
        Game_ClearScriptActive();
        if (update.party) Scene_SetupParty(update.party);
        g_ScenarioState.step = 0;
        if (escape && phase != 13) ++g_ScriptVarsReq.byte;
    } else if (update.request_delta) {
        g_ScriptVarsReq.byte += update.request_delta;
    }
    if (input.timer != update.timer) g_ScenarioState.timer = update.timer;
    g_ScenarioState.sub_step = update.phase;
}

MATCH void Scene_RunWhelpAwakening(void) {
    whelp_dispatch(0);
}

MATCH void Scene_RunWhelpEscape(void) {
    whelp_dispatch(1);
}
