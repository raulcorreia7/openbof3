#include "walk_cells.h"

static s32 walk_axis(s32 start, s32 end, int fraction, int wide) {
    const u32 fixed = TO_COORD((u32)start);
    if ((fraction != 0) != (wide != 0)) return (s32)fixed;
    return (s32)(fixed + TO_COORD((u32)end)) / 2;
}

MATCH static s32 Party_IsStepTooHighRead(s32 x, s32 y) {
    const s16 height = (s16)Area_HeightReadStep(x, y, SELF(Actor)->direction);
    return walk_step_high(g_ScratchPad.cells.bytes[0], height);
}

MATCH s32 Party_ClassifyStepCell(s32 x0, s32 y0, s32 x1, s32 y1) {
    const Actor* actor = SELF(Actor);
    const int wide = actor->voice_flags.scene_flag;
    const s32 x = walk_axis(x0, x1, COORD_FRAC(actor->pos.x), wide);
    const s32 y = walk_axis(y0, y1, COORD_FRAC(actor->pos.y), wide);
    const u8 cell = (u8)AREA_CELL_CODE_S16(x0, y0);
    const u8 approach = (u8)AREA_CELL_CODE_S16(x1, y1);
    int open = 0;
    if (cell == (AREA_CELL_SOLID | 1)) {
        open = (g_Self == (void*)&g_Game.indicator ? g_Game.indicator.param.value :
                g_GameState->status.field.flags.unsigned_value) & 1;
    }
    const struct WalkSample plan = walk_sample(cell, approach, SELF(Actor)->direction, SELF(Actor)->vars[2],
                                               g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP, open);
    // A low ledge sample falls through to a fresh step read.
    if (plan.drop && Party_IsStepTooHighRead(x, y)) return AREA_CELL_LEDGE;
    if (plan.step && Party_IsStepTooHighRead(x, y)) return GAME_NONE;
    return (s32)plan.code;
}
