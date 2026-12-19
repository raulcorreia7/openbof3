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

static WhelpDispatch whelp_prepare(enum WhelpSequence sequence) {
    WhelpDispatch frame = {0};
    frame.sequence = sequence;
    frame.phase = g_ScenarioState.sub_step;
    frame.timer = g_ScenarioState.timer;
    frame.strength = g_ScriptVars[2];
    frame.request = g_ScriptVarsReq.byte;
    session_whelp_prepare(&frame);
    g_ScenarioState.sub_step = (u8)frame.phase;
    g_ScenarioState.timer = (u16)frame.timer;
    g_ScriptVars[2] = (u8)frame.strength;
    return frame;
}

static void whelp_dispatch(int escape) {
    WhelpDispatch input = whelp_prepare(escape ? WHELP_ESCAPE : WHELP_AWAKENING);
    const unsigned phase = input.phase;
    const unsigned index = phase == 14 ? input.timer : g_FrameCount;
    if (escape && !phase && g_GameArea.cell_type < sizeof(g_SceneWhelpRoomSteps))
        input.room_step = g_SceneWhelpRoomSteps[g_GameArea.cell_type];
    input.frame = g_FrameCount;
    input.blocked = g_PartyLeaderMode[0] == 2;
    input.idle = WINDOW_EFFECT_IDLE();
    input.quake = (s8)g_SceneQuakeOffsets[index % sizeof(g_SceneQuakeOffsets)];
    input.roll = whelp_roll;
    input.ready = whelp_ready;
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
    if (update.white_out) {
        // The white-out observer sees the decremented count, then the phase advances.
        g_ScenarioState.timer = (u16)update.timer;
        UI_ModeSet(UI_MODE_WHITE_OUT);
    }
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
        const u32 delta = (u32)update.shake * 2048u;
        g_Actors[2].pos.x.fixed = (s32)((u32)g_Actors[2].pos.x.fixed + delta);
        g_Actors[2].pos.y.fixed = (s32)((u32)g_Actors[2].pos.y.fixed - delta);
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
    if (!session_whelp_commit(input.sequence, &update)) return;
    if (!update.white_out && input.timer != update.timer) g_ScenarioState.timer = (u16)update.timer;
    g_ScenarioState.sub_step = (u8)update.phase;
}

MATCH void Scene_RunWhelpAwakening(void) {
    whelp_dispatch(0);
}

MATCH void Scene_RunWhelpEscape(void) {
    whelp_dispatch(1);
}
