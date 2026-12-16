#include "walk_cells.h"

MATCH static u8 Party_EvalWalkCells3(u8 a, u8 b, s8 c) {
    const u8 slots[PARTY_WALK_CELL_3_COUNT] = {a, b, (u8)c};
    return (u8)walk_cells(g_ScratchPad.cells.bytes, sizeof(g_ScratchPad.cells.bytes), slots, sizeof(slots), 0,
                          SELF(Actor)->direction & 1);
}

MATCH static s32 Party_EvalWalkCells5(u8 a, u8 b, u8 c, u8 d, u8 e) {
    const u8 slots[PARTY_WALK_CELL_5_COUNT] = {a, b, c, d, e};
    return (s32)walk_cells(g_ScratchPad.cells.bytes, sizeof(g_ScratchPad.cells.bytes), slots, sizeof(slots), 1,
                           SELF(Actor)->direction & 1);
}

MATCH static s32 Party_MapSpecialCellAction(s32 selector) {
    return (s32)walk_cell_action(g_ScratchPad.cells.bytes[selector & BYTE_MASK]);
}

MATCH static bool Party_ResolveBlockedFacing(void) {
    switch (walk_blocked_facing(PAD_A, PAD_B, PAD_C)) {
    case WALK_STOP: return 1;
    case WALK_HORIZONTAL: Actor_SnapFacing(FACING_UP_RIGHT, FACING_DOWN_RIGHT, FACING_RIGHT); break;
    case WALK_VERTICAL: Actor_SnapFacing(FACING_DOWN_RIGHT, FACING_DOWN_LEFT, FACING_DOWN); break;
    case WALK_CLOCKWISE: SELF(Actor)->direction = (SELF(Actor)->direction + 1) & 7; break;
    }
    return 0;
}
