#include "session_placement.h"

static int placement_cell_code(void* context, int cell_x, int cell_y) {
    (void)context;
    return (int)Area_CellGetCode((s16)cell_x, (s16)cell_y);
}

static int placement_cell_test_corners(void* context, int pos_x, int pos_y, int flag, int wanted_code,
                                       unsigned char mask_cells) {
    (void)context;
    return (int)Area_CellTestCorners(pos_x, pos_y, flag, wanted_code, mask_cells);
}

static int placement_height_read(void* context, int pos_x, int pos_y) {
    (void)context;
    return (int)Area_HeightRead(pos_x, pos_y);
}

static struct PlacementHeightStep placement_height_step(void* context, int pos_x, int pos_y,
                                                        unsigned direction) {
    struct PlacementHeightStep step;

    (void)context;
    step.height = (int)Area_HeightReadStep(pos_x, pos_y, (u8)direction);
    step.active = g_ScratchPad.cells.bytes[0] != 0;
    return step;
}

static int placement_find_actor(void* context, int pos_x, int pos_y, int mode) {
    (void)context;
    return (int)Actor_FindInRange(pos_x, pos_y, mode);
}

static int placement_actor_height(void* context) {
    (void)context;
    return (int)COORD_INT(SELF(Actor)->pos.z);
}

static void placement_set_actor_height(void* context, int height) {
    (void)context;
    COORD_INT(SELF(Actor)->pos.z) = (s16)height;
}

static int placement_field_flags(void* context) {
    (void)context;
    return (int)g_Game.current->status.field.flags.unsigned_value;
}

MATCH u8 Game_TestMapCells(s32 pos_x, s32 pos_y, s32 flag, s32 wanted_code, u8 mask_cells) {
    struct PlacementMapCells query;

    query.pos_x = (int)pos_x;
    query.pos_y = (int)pos_y;
    query.flag = (int)flag;
    query.wanted_code = (int)wanted_code;
    query.mask_cells = (unsigned char)mask_cells;
    query.context = 0;
    query.cell_code = placement_cell_code;
    return (u8)session_placement_map_cells(&query);
}

MATCH s32 Game_TestPlacement(s32 pos_x, s32 pos_y, s32 probe_flag, s16 probe_range) {
    struct PlacementProbe query;

    query.pos_x = (int)pos_x;
    query.pos_y = (int)pos_y;
    query.probe_flag = (int)probe_flag;
    query.probe_range = (short)probe_range;
    query.context = 0;
    query.cell_test_corners = placement_cell_test_corners;
    query.height_read = placement_height_read;
    query.height_step = placement_height_step;
    query.find_actor = placement_find_actor;
    query.actor_height = placement_actor_height;
    query.set_actor_height = placement_set_actor_height;
    query.field_flags = placement_field_flags;
    return (s32)session_test_placement(&query);
}
