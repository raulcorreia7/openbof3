#include "session_cell_walk.h"

enum { CELL_WALK_SURFACE = 0xD0, CELL_WALK_MODE = 5, CELL_FALL_MODE = 6, CELL_FALL_LINK = 1 << 9 };

static struct CellNeighbor cell_target(unsigned facing, unsigned steps) {
    const Offset2 delta = g_FacingStepOffsets[facing];
    const Actor* actor = SELF(Actor);
    return (struct CellNeighbor){(s32)((u32)actor->pos.x.fixed + (u32)delta.x * steps),
                                 (s32)((u32)actor->pos.y.fixed + (u32)delta.y * steps)};
}

int cell_open(unsigned facing) {
    const unsigned size = SELF(Actor)->voice_flags.scene_flag;
    const struct CellNeighbor p = cell_target(facing, size + 1);
    return !(Game_TestPlacement(p.x, p.y, size, COORD_INT(SELF(Actor)->pos.z)) & BYTE_MASK) &&
           (Area_CellTestCorners(p.x, p.y, size, CELL_WALK_SURFACE, 0) & BYTE_MASK);
}

struct CellNeighbor cell_neighbor(unsigned facing) {
    return cell_target(facing, 1);
}
struct CellHeight cell_height(int x, int y, unsigned facing) {
    const s16 rise = (s16)Area_HeightReadStep(x, y, (u8)facing);
    return (struct CellHeight){rise, g_ScratchPad.cells.bytes[0]};
}
int cell_floor(int x, int y) {
    return Area_HeightRead(x, y);
}

static void cell_walk_start(void) {
    SELF(Actor)->timer = 0;
    SELF(Actor)->param.value = SELF(Actor)->direction;
    g_Game.current->u.field.counter.unsigned_value = FIELD_RUN_RATE;
    SELF(Actor)->vars[0] = PARTY_CELL_WALK_STEP_MOVE;
}

static void cell_walk_move(void) {
    if (!SELF(Actor)->timer) {
        if (Area_CellTestCorners(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed,
                                 SELF(Actor)->voice_flags.scene_flag, CELL_WALK_SURFACE, 0) &
            BYTE_MASK) {
            g_Game.current->u.field.counter.value = FIELD_WALK_RATE;
            SELF(Actor)->direction = SELF(Actor)->param.value;
            Script_Request(SELF(Actor)->direction);
            g_Game.current->u.field.mode.value = 0;
            SELF(Actor)->header.mode = 1;
            SELF(Actor)->header.step = 0;
            SELF(Actor)->vars[0] = PARTY_CELL_WALK_STEP_START;
            return;
        }
        SELF(Actor)->direction = (u8)session_cell_facing(SELF(Actor)->direction, COORD_INT(SELF(Actor)->pos.z));
        if (session_cell_ledge(SELF(Actor)->direction, SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed,
                               SELF(Actor)->voice_flags.scene_flag)) {
            Script_Request(SELF(Actor)->direction);
            SELF(Actor)->header.step = PARTY_MOVE_STEP_JUMP;
            SELF(Actor)->vars[0] = PARTY_CELL_WALK_STEP_START;
            return;
        }
        if (!(Party_GetWalkType() & BYTE_MASK)) {
            ++SELF(Actor)->direction;
            Party_GetWalkType();
        }
        const int facing = session_field_facing(FIELD_DIRECTIONS(g_PadStates[0].held));
        if (facing >= 0) SELF(Actor)->param.value = (u8)facing;
        Script_Request((SELF(Actor)->param.value + 8) & BYTE_MASK);
        Area_RunWalk();
    }
    --SELF(Actor)->timer;
    Actor_MovementUpdate();
    Script_AnimStepLoop();
}

MATCH void Party_CellWalkUpdate(void) {
    g_Game.current->u.field.mode.unsigned_value = CELL_WALK_MODE;
    if (SELF(Actor)->vars[0] == PARTY_CELL_WALK_STEP_START)
        cell_walk_start();
    else if (SELF(Actor)->vars[0] == PARTY_CELL_WALK_STEP_MOVE)
        cell_walk_move();
    // Movement advances animation inside the step and again at dispatch.
    Script_AnimStepLoop();
}

MATCH void Party_FallThroughUpdate(void) {
    g_Game.current->u.field.mode.unsigned_value = CELL_FALL_MODE;
    if (SELF(Actor)->vars[0] == PARTY_FALL_THROUGH_STEP_START) {
        SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 7));
        Area_RequestLinkAtCell(COORD_INT(SELF(Actor)->pos.x), COORD_INT(SELF(Actor)->pos.y));
        SELF(Actor)->vel.z = 0;
        Script_Request(SELF(Actor)->direction);
        SELF(Actor)->vars[0] = PARTY_FALL_THROUGH_STEP_SPIN;
    } else if (SELF(Actor)->vars[0] == PARTY_FALL_THROUGH_STEP_SPIN) {
        const struct CellFall fall =
            session_cell_spin(SELF(Actor)->direction, COORD_INT(SELF(Actor)->pos.z), SELF(Actor)->vel.z);
        SELF(Actor)->direction = (u8)fall.facing;
        COORD_INT(SELF(Actor)->pos.z) = (s16)fall.height;
        SELF(Actor)->vel.z = fall.speed;
        Script_Request(SELF(Actor)->direction);
        const int floor = Area_HeightRead(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed);
        if (session_cell_exit(floor, COORD_INT(SELF(Actor)->pos.z)) && g_GameRequest != GAME_REQUEST_AREA_CHANGE) {
            g_GameRequest = GAME_REQUEST_AREA_CHANGE;
            g_AreaWalkFlags |= CELL_FALL_LINK;
        }
    }
}
