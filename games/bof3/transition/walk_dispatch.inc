#include "walk_dispatch.h"

struct WalkActor walk_actor(void) {
    const Actor* actor = SELF(Actor);
    enum { IGNORE_TERRAIN = 1 << 10 };
    return (struct WalkActor){actor->direction, actor->voice_flags.scene_flag, g_Game.flags & IGNORE_TERRAIN,
                              COORD_FRAC(actor->pos.x), COORD_FRAC(actor->pos.y),
                              g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP};
}

struct WalkGoal walk_fill(int wide) {
    const Actor* actor = SELF(Actor);
    const int dx = (s8)g_FacingCellSteps[actor->direction].x;
    const int dy = (s8)g_FacingCellSteps[actor->direction].y;
    const s16 x = (s16)(COORD_INT(actor->pos.x) + (wide && dx == 1));
    const s16 y = (s16)(COORD_INT(actor->pos.y) + (wide && dy == 1));
    const s16 ahead_x = (s16)(x + dx), ahead_y = (s16)(y + dy);
    if (wide) Area_FillWideWalkCells(ahead_x, ahead_y, x, y);
    else Area_CheckWalkCells(ahead_x, ahead_y);
    return (struct WalkGoal){ahead_x, ahead_y};
}

// Project the original centre, side and outer sample indices. Later calls
// still observe the results that earlier probes stored in the work area.
void walk_stage(int wide, int corner, int leading, int spread, int horizontal) {
    if (corner) {
        PAD_A = wide ? Party_EvalWalkCells5(1,2,3,4,5) : Party_EvalWalkCells3(1,2,3);
        PAD_B = wide ? Party_EvalWalkCells5(4,5,0,0,0) : Party_EvalWalkCells3(2,0,0);
        PAD_C = wide ? Party_EvalWalkCells5(2,3,0,0,0) : Party_EvalWalkCells3(3,0,0);
    } else if (leading) {
        const u8 near = horizontal ? 2 : 4;
        PAD_A = wide ? Party_EvalWalkCells5(near, near + 1, 0, 0, 0) : Party_EvalWalkCells3(1,0,0);
    } else if (wide) {
        const u8 near = horizontal ? 2 : 4;
        const u8 far = horizontal ? 6 : 7;
        PAD_A = Party_EvalWalkCells5(near + 1, near, far, 0, 0);
        if (spread) {
            PAD_B = Party_EvalWalkCells3(near + 1, 0, 0);
            PAD_C = Party_EvalWalkCells3(far, 0, 0);
            g_ScratchPad.cells.bytes[11] = Party_EvalWalkCells3(near, 0, 0);
        }
    } else {
        const u8 near = horizontal ? 3 : 2;
        PAD_A = Party_EvalWalkCells3(near, near + 2, 0);
    }
}

unsigned walk_cell(unsigned slot) { return g_ScratchPad.cells.bytes[slot]; }
unsigned walk_exit(unsigned slot) { return (u8)Party_MapSpecialCellAction((s32)slot); }
void walk_face(unsigned facing) { SELF(Actor)->direction = (u8)facing; }
void walk_snap(int horizontal) {
    if (horizontal) Actor_SnapFacing(FACING_UP_RIGHT, FACING_DOWN_RIGHT, FACING_RIGHT);
    else Actor_SnapFacing(FACING_DOWN_RIGHT, FACING_DOWN_LEFT, FACING_DOWN);
}

int walk_resolve(int wide) { return wide ? Party_ResolveBlockedFacing() : walk_resolve_corner(0); }

int walk_avoid(int horizontal, int wide, unsigned facing, unsigned code) {
    const int first = wide ? 9 : horizontal ? 3 : 2;
    return (u8)Actor_SnapFacingByCells(first, first + (wide ? 1 : 2), (s8)facing, (s32)code);
}

int walk_high(struct WalkGoal goal, int horizontal, int offset, int half) {
    const Actor* actor = SELF(Actor);
    const s16 x = COORD_INT(actor->pos.x), y = COORD_INT(actor->pos.y);
    const s16 gx = (s16)goal.x, gy = (s16)goal.y;
    if (offset) {
        if (horizontal) return (u8)Area_IsStepTooHigh(x, (s16)(x + offset), gy, gy, FACING_RIGHT);
        return (u8)Area_IsStepTooHigh(gx, gx, y, (s16)(y + offset), FACING_UP);
    }
    const s32 px = horizontal ? (s32)(s16)(x + (half ? x + 1 : gx)) * 32768 : (s32)gx * 65536;
    const s32 py = horizontal ? (s32)gy * 65536 : (s32)(s16)(y + (half ? y + 1 : gy)) * 32768;
    const s16 height = (s16)Area_HeightReadStep(px, py, horizontal && !half ? FACING_RIGHT : FACING_UP);
    return walk_step_high(g_ScratchPad.cells.bytes[0], height);
}

void walk_redirect(struct WalkGoal goal) {
    Area_WalkTurnFromHighStep((s16)goal.x, (s16)goal.y);
}

MATCH s32 Party_GetWalkType(void) { return (u8)session_walk_terrain(); }
