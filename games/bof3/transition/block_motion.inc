#include "session_block_motion.h"

static int block_find_in_range(int x, int y, int reach) { return (int)Actor_FindInRange(x, y, reach); }

static void block_signal_pending(unsigned slot) { g_Actors[slot].interaction_flags |= ACTOR_INTERACTION_PENDING; }

static int block_cell_is_solid(int cell_x, int cell_y) {
    return Actor_BlockIsCellSolid((s16)cell_x, (s16)cell_y) != 0;
}

static int block_height_sample(int x, int y) { return (int)Area_HeightSample(x, y); }

static void block_height_set(int x, int y, unsigned value) { Area_HeightSet(x, y, (u8)value); }

static unsigned block_cell_get(int x, int y) { return (unsigned)Area_CellGetCode(x, y); }

static void block_cell_set(int x, int y, unsigned code) { Area_CellSetCode(x, y, (s32)code); }

static struct BlockCellEffects block_cell_effects(void) {
    struct BlockCellEffects effects;
    effects.height_set = block_height_set;
    effects.cell_get = block_cell_get;
    effects.cell_set = block_cell_set;
    return effects;
}

MATCH void Actor_BlockUpdate(void) {
    switch (SELF(Actor)->header.mode) {
    case ACTOR_BLOCK_MODE_START:
        Actor_BlockStart();
        return;
    case ACTOR_BLOCK_MODE_WAIT:
        Actor_BlockWait();
        return;
    case ACTOR_BLOCK_MODE_SLIDE:
        Actor_BlockSlide();
        return;
    case ACTOR_BLOCK_MODE_SHATTER:
        Actor_BlockShatter();
        return;
    default:
        return;
    }
}

MATCH void Actor_BlockStart(void) {
    const struct BlockStart start = session_block_start(SELF(Actor)->header.mode, SELF(Actor)->param.value);
    SELF(Actor)->direction = (u8)start.direction;
    SYS_InitScratchpad((u8*)((AreaLoad*)g_AreaLoads[g_GameArea.area_id])->def_rows +
                       (start.scratch_row * sizeof(AreaDefRow)));
    SELF(Actor)->tint.delta.r = (s8)start.tint_r;
    SELF(Actor)->voice_flags.raw = start.voice_flags;
    SELF(Actor)->tint.delta.g = (s8)start.tint_g;
    SELF(Actor)->tint.delta.b = (s8)start.tint_b;
    SELF(Actor)->vel.x = 0;
    SELF(Actor)->vel.y = 0;
    SELF(Actor)->vel.z = 0;
    SELF(Actor)->timer = 0;
    Actor_BlockClaimCells();
    SELF(Actor)->param.value = (u8)start.param;
    SELF(Actor)->header.mode = (u8)start.mode;
    Actor_ProjectForDraw();
}

MATCH void Actor_BlockWait(void) {
    s32 copy_count;
    s32 copy_index;
    u8* copy_dest;

    if (g_SysThreads[0].tail.game_entry.state != GAME_MODE_AREA_LOAD) {
        if (g_SysThreads[0].tail.game_entry.request == GAME_REQUEST_AREA_CHANGE) {
            Actor_BlockReleaseCells();
            goto next_step;
        }
        if (SELF(Actor)->param.value != 0) {
            const struct BlockPush push = session_block_push(
                g_Game.members[0].facing, g_FacingOffsets[g_Game.members[0].facing].x,
                g_FacingOffsets[g_Game.members[0].facing].y, SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed);
            SELF(Actor)->direction = (u8)push.direction;
            SELF(Actor)->vel.x = push.vx;
            SELF(Actor)->vel.y = push.vy;
            SELF(Actor)->timer = (u8)push.timer;
            Actor_BlockReleaseCells();
            if (session_block_push_response(Actor_BlockIsPathBlocked(push.move_x, push.move_y)) ==
                BLOCK_RESPONSE_SHATTER) {
                copy_dest = MEM_PTR(u8, BATTLE_SCRIPT_TABLE);
                copy_count = *SELF(Actor)->range_54.table * 0x28;
                copy_index = 0;
                if (copy_count > 0) {
                    do {
                        *copy_dest = *SELF(Actor)->script;
                        copy_index += 1;
                        SELF(Actor)->script = (u8*)SELF(Actor)->script + 1;
                        copy_dest += 1;
                    } while (copy_index < copy_count);
                }
                SELF(Actor)->script = MEM_PTR(u8, BATTLE_SCRIPT_TABLE);
                Actor_ShatterBuildShards();
                Actor_ShatterStartDust();
                SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 14));
                SELF(Actor)->header.mode = ACTOR_BLOCK_MODE_SHATTER;
            } else {
                SELF(Actor)->header.mode = ACTOR_BLOCK_MODE_SLIDE;
                Actor_BlockSlide();
                return;
            }
        }
    }
next_step:
    if (g_GameRequest != GAME_REQUEST_BATTLE) {
        Actor_ProjectForDraw();
    }
}

MATCH void Actor_BlockSlide(void) {
    Actor* work = SELF(Actor);
    const struct BlockSlide slide = session_block_slide(
        work->pos.x.fixed, work->pos.y.fixed, work->vel.x, work->vel.y, work->timer,
        LOHU(g_GameArea.area_id) == AREA_ID_ANGEL_TOWER_LOWER);
    work->timer = (u8)slide.timer;
    work->pos.x.fixed = slide.x;
    work->pos.y.fixed = slide.y;
    if (slide.finished) {
        if (slide.flag == BLOCK_FLAG_SET) SYS_SetFlag(g_SaveData.scene_event_flags, 54);
        else if (slide.flag == BLOCK_FLAG_CLEAR) SYS_ClearFlag(g_SaveData.scene_event_flags, 54);
        Actor_BlockClaimCells();
        work->param.value = 0;
        work->header.mode = ACTOR_BLOCK_MODE_WAIT;
    }
    Actor_ProjectForDraw();
}

MATCH void Actor_BlockShatter(void) {
    const struct BlockShatter shatter = session_block_shatter(SELF(Actor)->timer);
    SELF(Actor)->timer = (u8)shatter.timer;
    if (shatter.clear) {
        if (LOHU(g_GameArea.area_id) == AREA_ID_CONTAINER_YARD) {
            SYS_SetFlag(g_SaveData.scene_event_flags, 68);
        }
        Actor_Clear();
        return;
    }
    Actor_ShatterSpinShards();
    Actor_ShatterRunDust();
    Actor_ProjectForDraw();
}

MATCH static bool Actor_BlockIsPathBlocked(s32 point_x, s32 point_y) {
    struct BlockPathProbe probe;
    probe.x = point_x;
    probe.y = point_y;
    probe.find = block_find_in_range;
    probe.signal = block_signal_pending;
    probe.solid = block_cell_is_solid;
    probe.height = block_height_sample;
    return session_block_path_blocked(probe) != 0;
}

MATCH static s32 Actor_BlockIsCellSolid(s16 map_x, s16 map_y) {
    return session_block_cell_solid((unsigned)Area_CellGetCode(map_x, map_y));
}

MATCH static void Actor_BlockClaimCells(void) {
    Actor* actor = SELF(Actor);
    actor->vel.z = (s32)session_block_claim(actor->pos.x.fixed, actor->pos.y.fixed, block_cell_effects());
}

MATCH static void Actor_BlockReleaseCells(void) {
    Actor* actor = SELF(Actor);
    const struct BlockSavedCells* saved = SELF(BlockSavedCells);
    const unsigned packed = (unsigned)saved->cells[0] | ((unsigned)saved->cells[1] << 8) |
                            ((unsigned)saved->cells[2] << 16) | ((unsigned)saved->cells[3] << 24);
    session_block_release(actor->pos.x.fixed, actor->pos.y.fixed, packed, block_cell_effects());
}
