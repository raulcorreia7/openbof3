#include "session_collision.h"

static s16 terrain_height_at(s32 x, s32 y, u8 mode, u8* step) {
    const u8* bundle = AREA_MAP_BYTES;
    const s8* lifts = (const s8*)(bundle + g_AreaMapBundle.height_offset * 4);
    return session_terrain_height(x, y, bundle[0], g_AreaMapBundle.height, (const s8*)AREA_MAP_CELLS, lifts,
                                  g_AreaHeightOffsetEnabled, mode, step);
}

MATCH s16 Area_HeightSample(s32 x, s32 y) {
    return terrain_height_at(x, y, 0, 0);
}

MATCH s32 Area_HeightGet(s32 x, s32 y, u8 mode) {
    return terrain_height_at(x, y, mode, &g_ScratchPad.cells.bytes[0]);
}

MATCH void Area_HeightEnableOffset(void) {
    const u8 flags = SELF(ActorBase) == &g_Game.indicator ? g_Game.indicator.param.value
                                                          : g_Game.current->status.field.flags.unsigned_value;
    if (flags & 1) g_AreaHeightOffsetEnabled = 1;
}

MATCH s16 Area_HeightRead(s32 x, s32 y) {
    Area_HeightEnableOffset();
    const s16 height = Area_HeightSample(x, y);
    g_AreaHeightOffsetEnabled = 0;
    return height;
}

MATCH s32 Area_HeightReadStep(s32 x, s32 y, u8 mode) {
    Area_HeightEnableOffset();
    const s32 height = Area_HeightGet(x, y, mode);
    g_AreaHeightOffsetEnabled = 0;
    return height;
}
