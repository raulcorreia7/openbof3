#include "session_cage.h"

static void cage_state(CageState state) {
    g_ScenarioState.sub_step = (u8)state.phase;
    g_ScenarioState.timer = (u16)state.timer;
    g_ScriptVars[1] = (u8)state.taps;
    g_ScriptVarsReq.byte = (u8)state.idle;
    g_ScriptVars[2] = (u8)state.signal;
}

static void cage_motion(CageUpdate cue) {
    g_ScratchPad.area_load_record = (s16*)(((AreaLoad*)g_AreaLoads[g_GameArea.area_id])->route_points + 0x12);
    s16* offset = g_ScratchPad.area_load_record;
    if (cue.tilt) {
        offset[0] = (s16)(cue.x * 2);
        offset[1] = (s16)(cue.y * 2);
        g_PartyActors[2].angle.x += cue.x * 64;
        g_PartyActors[2].angle.y += cue.y * 64;
        SND_SEPlay(EMI_SE_ID(SND_BANK_AREA, 4));
    } else {
        cue.x = RANDOM_MASK(7) - 3;
        cue.y = RANDOM_MASK(7) - 3;
        offset[0] = (s16)cue.x;
        offset[1] = (s16)cue.y;
        g_PartyActors[2].angle.x = cue.x < 0 ? -64 : 64;
        g_PartyActors[2].angle.y = cue.y < 0 ? -64 : 64;
    }
    if (cue.direction >= 0) {
        SELF_SET((u8*)g_Actors);
        g_Actors[0].direction = (u8)cue.direction;
        Script_Request(g_Actors[0].direction);
    }
    if (cue.rattle) SND_SEPlay(EMI_SE_ID(SND_BANK_AREA, 4));
}

MATCH void Scene_RunCageEscape(void) {
    // The train scroll wraps the party and the camera together before the script dispatch.
    if ((g_FrameCount & 31) == 0) g_ScriptVars[3] = RANDOM_MASK(7);
    if (g_ScriptVars[2] < 20 && g_AreaCameraY == 0x5000) {
        g_AreaCameraY = 0x3000;
        g_AreaTileOriginY += 32;
        g_AreaScrollTargetCoordY.fixed += TO_COORD(32);
        g_AreaFocus.y.fixed += TO_COORD(32);
        g_PartyActor1Y += TO_COORD(32);
        g_PartyPos.y.fixed += TO_COORD(32);
        Area_CellRefreshGrid();
    }

    const u16 pad = g_PadStates[0].pressed;
    const SceneCagePadDir binding = g_SceneCagePadPairs[pad >> 12];
    const CageInput input = {
        {g_ScenarioState.sub_step, g_ScenarioState.timer, g_ScriptVars[1], g_ScriptVarsReq.byte, g_ScriptVars[2]},
        g_FrameCount, g_Actors[0].direction, WINDOW_EFFECT_IDLE(), pad & PADLup, pad & PADLright, pad & PADLdown,
        pad & PADLleft, binding.active ? binding.direction : -1};
    const CageUpdate cue = session_cage(input);
    if (cue.woods) {
        g_AreaDrawFlags = 0;
        g_Game.flags &= ~(GAME_FLAG_SCROLL_LOCK | GAME_FLAG_MENU_LOCK);
        g_Game.members[0].active_flags &= 0xDF;
        Game_RequestAreaChange(AREA_ID_CEDAR_WOODS_BEFORE_NUE, TO_COORD(87), TO_COORD(4), FACING_LEFT);
        Scene_RequestChapterAdvance();
        return;
    }
    if (cue.clear_before) g_PartyActors[2].angle.x = g_PartyActors[2].angle.y = 0;
    // Effects can read the script before the phase and timer advance.
    if (cue.start || cue.tilt || cue.rattle || cue.fade_out) cage_state(cue.during);
    if (cue.start) {
        g_AreaDrawFlags = AREA_DRAW_ALL_FLAGS;
        UI_ModeSet(UI_MODE_FADE_IN);
        SND_SEPlay(EMI_SE_ID(SND_BANK_AREA, 3));
    }
    if (cue.tilt || cue.rattle) cage_motion(cue);
    if (cue.fade_out) UI_ModeSet(UI_MODE_FADE_OUT);
    if (cue.clear_after) g_PartyActors[2].angle.x = g_PartyActors[2].angle.y = 0;
    cage_state(cue.after);
}
