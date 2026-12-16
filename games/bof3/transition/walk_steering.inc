#include "walk_cells.h"
#include "session_walk.h"

MATCH void Actor_SnapFacing(u8 first, u8 second, u8 target) {
    Actor* actor = SELF(Actor);
    actor->direction = (u8)session_walk_turn(actor->direction, first, second, target);
}

MATCH bool Actor_SnapFacingByCells(s32 first, s32 second, s8 target, s32 expected) {
    const u8* cells = g_ScratchPad.cells.bytes;
    Actor* actor = SELF(Actor);
    const struct WalkHeading heading = session_walk_avoid(actor->direction, (u8)target,
                                                          cells[first & BYTE_MASK] == (u8)expected,
                                                          cells[second & BYTE_MASK] == (u8)expected);
    actor->direction = (u8)heading.facing;
    return heading.blocked != 0;
}

// Narrow the sum before taking the half-tile sample to preserve the original wrap.
static s32 walk_midpoint(s16 a, s16 b) {
    return (s32)(s16)(a + b) * 32768;
}

MATCH s32 Area_IsStepTooHigh(s16 x0, s16 x1, s16 y0, s16 y1, u8 mode) {
    const s16 height = (s16)Area_HeightReadStep(walk_midpoint(x0, x1), walk_midpoint(y0, y1), mode);
    return walk_step_high(g_ScratchPad.cells.bytes[0], height);
}

MATCH void Area_WalkTurnFromHighStep(s16 x, s16 y) {
    unsigned edge;
    for (edge = 0; edge < 4; ++edge) {
        const Actor* actor = SELF(Actor);
        if (actor->direction & 1) return;
        const struct WalkProbe probe = session_walk_edge(COORD_INT(actor->pos.x), COORD_INT(actor->pos.y),
                                                         x, y, actor->direction, edge);
        const struct WalkSpan span = probe.span;
        if (!Area_IsStepTooHigh((s16)span.x0, (s16)span.x1, (s16)span.y0, (s16)span.y1,
                                probe.horizontal ? FACING_RIGHT : FACING_UP)) continue;
        if (probe.horizontal) Actor_SnapFacing(FACING_UP_RIGHT, FACING_DOWN_RIGHT, FACING_RIGHT);
        else Actor_SnapFacing(FACING_DOWN_RIGHT, FACING_DOWN_LEFT, FACING_DOWN);
    }
}

static void walk_fill_cells(s16 from_x, s16 from_y, s16 to_x, s16 to_y, int wide) {
    enum { SINGLE_SAMPLES = 5, WIDE_SAMPLES = 7 };
    unsigned index;
    for (index = 0; index < (wide ? WIDE_SAMPLES : SINGLE_SAMPLES); ++index) {
        const Actor* actor = SELF(Actor);
        const int x = COORD_INT(actor->pos.x), y = COORD_INT(actor->pos.y);
        const struct WalkSpan path = {from_x, from_y, wide ? to_x : x, wide ? to_y : y};
        const struct WalkSpan span = session_walk_sample(x, y, path, wide, index);
        g_ScratchPad.cells.bytes[1 + index] = (u8)Party_ClassifyStepCell(span.x0, span.y0, span.x1, span.y1);
    }
}

MATCH void Area_CheckWalkCells(s16 x, s16 y) {
    walk_fill_cells(x, y, 0, 0, 0);
}

MATCH void Area_FillWideWalkCells(s16 x, s16 y, s16 to_x, s16 to_y) {
    walk_fill_cells(x, y, to_x, to_y, 1);
}
