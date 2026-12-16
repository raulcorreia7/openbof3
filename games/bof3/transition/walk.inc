#include "session_walk.h"

// Hooks can change the active task. Both observe the same coordinates and the
// caller regains its task only after the last handler returns.
static s32 walk_test(s32 x, s32 y, WalkHook scenario, WalkHook fallback) {
    Actor* saved = SELF(Actor);
    const int result = session_walk_hook(x, y, scenario, fallback);
    SELF_SET(saved);
    return result;
}

MATCH s32 Area_IsStepBlocked(s32 x, s32 y) {
    return walk_test(x, y, g_ScenarioHandlers[g_ScenarioState.scenario_id]->step_test, Area_RunCellHook);
}

MATCH s32 Area_TestStepHooks(s32 x, s32 y) {
    return walk_test(x, y, g_ScenarioHandlers[g_ScenarioState.scenario_id]->cell_test, Scene_RunReturnPointHook);
}

int walk_project(unsigned ticks, unsigned distance, int camera) {
    const unsigned direction = SELF(Actor)->direction;
    SELF(Actor)->timer = (u8)ticks;
    g_ScratchPad.cells.words[2] = SELF(Actor)->pos.x.fixed + g_FacingOffsets[direction].x * (s32)distance;
    g_ScratchPad.cells.words[3] = SELF(Actor)->pos.y.fixed + g_FacingOffsets[direction].y * (s32)distance;
    if (camera || !Area_IsStepBlocked(g_ScratchPad.cells.words[2], g_ScratchPad.cells.words[3])) return 0;
    return SELF(Actor)->header.mode == 2 ? 2 : 1;
}

struct WalkHeight walk_height(int stage) {
    const s32 height = Area_HeightReadStep(g_ScratchPad.cells.words[2], g_ScratchPad.cells.words[3], SELF(Actor)->direction);
    if (stage) Actor_StageScratchpadCell();
    return (struct WalkHeight){(s16)height, COORD_INT(SELF(Actor)->pos.z), g_ScratchPad.cells.bytes[0]};
}

void walk_read_floor(void) {
    Area_HeightRead(g_ScratchPad.cells.words[2], g_ScratchPad.cells.words[3]);
}

struct WalkLink walk_link(int stage) {
    if (stage) Actor_StageScratchpadCell();
    const int found = !(Area_RequestLinkAtCell(g_ScratchPad.cells.halves[2], g_ScratchPad.cells.halves[3]) & BYTE_MASK);
    return (struct WalkLink){found, SELF(void) == g_Game.members};
}

int walk_set_palette(void) {
    return Area_CellSetPalette(COORD_INT(g_Game.members[0].pos.x), COORD_INT(g_Game.members[0].pos.y)) & BYTE_MASK;
}

void walk_play_exit(int sound) {
    if (sound) SND_SEPlay(g_AreaExitSounds[g_ScratchPad.cells.bytes[1]]);
    Script_Request(sound ? (SELF(Actor)->direction >> 1) + 0x10 : SELF(Actor)->direction);
}

MATCH u8 Actor_StepWalk(void) {
    const u8 saved = SELF(Actor)->direction;
    const u8 terrain = Party_GetWalkType();
    const u8 index = g_Game.current->u.field.counter.unsigned_value;
    if (index >= ROUTE_SPEED_SCALE_COUNT || SELF(Actor)->direction >= FACING_COUNT) return 1;
    const struct WalkDecision decision = session_walk(terrain, SELF(Actor)->direction, g_RouteSpeedScale[index],
        SELF(Actor)->voice_flags.scene_flag, g_GameRequest == GAME_REQUEST_SCENE_CAMERA);
    if (decision.change_area) g_GameRequest = GAME_REQUEST_AREA_CHANGE;
    if (decision.walking) g_Game.walk_flags |= 0x20 | AREA_WALK_ENTRY_PENDING;
    if (decision.ladder) g_Game.walk_flags |= 0x80 | AREA_WALK_ENTRY_PENDING;
    if (decision.passage) g_Game.walk_flags |= 0x100 | AREA_WALK_ENTRY_PENDING;
    if (decision.stop_camera) g_AreaCameraSpeed = 0;
    if (decision.restore_facing) SELF(Actor)->direction = saved;
    return (u8)decision.action;
}
