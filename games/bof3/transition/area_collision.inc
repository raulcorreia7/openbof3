#include "session_collision.h"

static unsigned reach_clearance(int x, int y) { return Area_GetWidth(x, y) & BYTE_MASK; }

MATCH bool Area_IsWithinReach(s32 from_x, s32 from_y, s32 to_x, s32 to_y, u8 reach, u8 other_reach) {
    return session_reach_separated(from_x, from_y, to_x, to_y, reach, other_reach) != 0;
}

MATCH s32 Area_CheckReach(s32 pos_x, s32 pos_y, s32 reach) {
    return session_reach_footprint(pos_x, pos_y, (u8)(reach & BYTE_MASK), reach_clearance);
}

MATCH u8 Area_CellIsBlocked(u16 cell_x, u16 cell_y) {
    return (u8)session_cell_blocked(Area_CellGetCode((s16)cell_x, (s16)cell_y));
}

MATCH s32 Area_IsStepTooHighAt(s32 x, s32 y) {
    const s32 step_height = Area_HeightGet(x, y, SELF(Actor)->direction & 0x7);
    return session_step_too_high(g_ScratchPad.cells.bytes[0] != 0, step_height);
}

MATCH s32 Area_CheckStepTooHigh(s32 x, s32 y) {
    return Area_IsStepTooHighAt(x, y) & BYTE_MASK;
}

unsigned climb_facing(void) { return SELF(Actor)->direction; }
void climb_flip_facing(void) { SELF(Actor)->direction ^= 0x4; }
unsigned climb_span(void) { return SELF(Actor)->voice_flags.raw; }
int climb_is_leader(void) { return SELF(Actor)->vars[2] == 0; }
int climb_can_scroll(void) {
    return ((g_Game.flags | g_Game.walk_flags) & (GAME_FLAG_SCROLL_LOCK | AREA_WALK_ENTRY_ACTIVE)) == 0;
}
int climb_anim_frame_due(void) { return (g_FrameCount & 0x3) == 0; }
unsigned climb_timer(void) { return SELF(Actor)->timer; }
unsigned climb_set_timer(unsigned ticks) {
    SELF(Actor)->timer = (u8)ticks;
    return SELF(Actor)->timer;
}
unsigned climb_counter(void) { return SELF(Actor)->counter; }
unsigned climb_set_counter(unsigned value) {
    SELF(Actor)->counter = (u8)value;
    return SELF(Actor)->counter;
}
int climb_height(void) { return (s16)COORD_INT(SELF(Actor)->pos.z); }
int climb_set_height(int z) {
    COORD_INT(SELF(Actor)->pos.z) = (s16)z;
    return (s16)COORD_INT(SELF(Actor)->pos.z);
}
int climb_shift_height(int delta) {
    Actor* actor = SELF(Actor);
    COORD_INT(actor->pos.z) = (s16)((u32)COORD_INT(actor->pos.z) + (u32)delta);
    return (s16)COORD_INT(actor->pos.z);
}
int climb_floor_height(void) {
    const Actor* actor = SELF(Actor);
    return Area_HeightRead(actor->pos.x.fixed, actor->pos.y.fixed);
}
int climb_ahead_height(void) {
    const Actor* actor = SELF(Actor);
    const s32 reach = actor->voice_flags.scene_flag + 2;
    const s32 target_x = actor->pos.x.fixed + g_FacingStepOffsets[actor->direction].x * reach;
    const s32 target_y = actor->pos.y.fixed + g_FacingStepOffsets[actor->direction].y * reach;
    return Area_HeightRead(target_x, target_y);
}
int climb_grip(void) { return g_AreaClimbHeightOffsets[g_Game.current->chr.character_id]; }
int climb_rise_step(void) { return g_AreaClimbRiseSteps[g_Game.current->chr.character_id]; }
void climb_set_step(unsigned step) { SELF(Actor)->header.step = (u8)step; }
void climb_set_phase(unsigned phase) { SELF(Actor)->vars[0] = (u8)phase; }
unsigned climb_prepare_walk(unsigned rate) {
    g_Game.current->u.field.counter.value = (s8)rate;
    Area_SetWalkVelocity();
    SELF(Actor)->vel.z = 0;
    return SELF(Actor)->timer;
}
void climb_move(void) { Actor_Move(); }
void climb_request_anim(unsigned script) { Script_Request(script & BYTE_MASK); }
void climb_select_anim(unsigned script) { Script_Select(script & BYTE_MASK); }
void climb_anim_loop(void) { Script_AnimStepLoop(); }
int climb_anim_step_once(void) { return (Script_AnimStepOnce() & BYTE_MASK) != 0; }
void climb_clear_palette(void) {
    const u8 slot = SELF(Actor)->vars[2];
    g_GfxPalettePending = 1;
    GAME_PALETTE_MIRROR_U16[(slot << 5) + 0x1F] = 0;
}
void climb_restore_palette(void) { GFX_PaletteLoad((SELF(Actor)->vars[2] << 6) + GAME_PALETTE_STAGE, 0); }
void climb_scroll_advance(int z) { Area_ScrollAdvance((s16)z); }
void climb_scroll_walk(void) { Area_ScrollUpdateWalk(); }
void climb_finish_exit(void) {
    Actor_ClearVelocity();
    g_Game.current->u.field.mode.unsigned_value = 0;
    SELF(Actor)->header.mode = 1;
    ACTOR_CLEAR_STEP();
    SELF(Actor)->vars[0] = 0;
    SELF(Actor)->vars[1] = 0;
}
void climb_leave_bottom(void) {
    g_Game.current->u.field.mode.unsigned_value = 0;
    SELF(Actor)->header.mode = 1;
    ACTOR_CLEAR_STEP();
}
void climb_begin_jump_fall(int gravity) {
    Actor_ClearVelocity();
    SELF(Actor)->gravity = (s8)gravity;
    SELF(Actor)->header.mode = 2;
    SELF(Actor)->header.step = PARTY_MOVE_STEP_JUMP;
    SELF(Actor)->vars[0] = PARTY_JUMP_STEP_FALL;
}
unsigned climb_leader_input(void) {
    if (g_Game.input & PADLup) return 1;
    if (g_Game.input & PADLdown) return 2;
    if (g_Game.input & g_InputMasks[FIELD_INPUT_INTERACT]) return 3;
    return 0;
}
struct ClimbFollowerState climb_follower_guide(void) {
    const s32 member = SELF(Actor)->vars[3];
    struct ClimbFollowerState out;
    out.target_climbing = g_Game.members[member].u.field.mode.unsigned_value == 3;
    out.target_height = (s16)COORD_INT(g_Game.members[member].pos.z);
    out.self_height = (s16)COORD_INT(SELF(Actor)->pos.z);
    return out;
}

MATCH void Area_Climb(void) { session_climb_dispatch(0, SELF(Actor)->header.step, SELF(Actor)->vars[0]); }
MATCH void Area_ClimbFollower(void) { session_climb_dispatch(1, SELF(Actor)->header.step, SELF(Actor)->vars[0]); }

MATCH void Area_ClimbStartGrab(void) { session_climb_start_grab(); }
MATCH void Area_ClimbMountApproachBegin(void) { session_climb_mount_approach_begin(); }
MATCH s32 Area_ClimbMountApproach(void) { return session_climb_mount_approach(); }
MATCH bool Area_ClimbMountTurn(void) { return session_climb_mount_turn() != 0; }
MATCH bool Area_ClimbMountTurnWait(void) { return session_climb_mount_turn_wait() != 0; }
MATCH s32 Area_ClimbMountLower(void) { return session_climb_mount_lower(); }
MATCH void Area_ClimbDismountBegin(void) { session_climb_dismount_begin(); }
MATCH s32 Area_ClimbDismountRise(void) { return session_climb_dismount_rise(); }
MATCH bool Area_ClimbDismountExitBegin(void) { return session_climb_dismount_exit_begin() != 0; }
MATCH s32 Area_ClimbDismountExit(void) { return session_climb_dismount_exit(); }

static struct CollisionActor collision_motion(const Actor* actor) {
    return (struct CollisionActor){actor->pos.x.fixed, actor->pos.y.fixed, (s16)COORD_INT(actor->pos.z),
                                   actor->vel.x, actor->vel.y, actor->voice_flags.scene_flag, actor->timer,
                                   actor->header.flags, actor == SELF(Actor), actor->option_flags & 0x80};
}

struct CollisionActor collision_actor_at(unsigned slot, int party) {
    const Actor* actor = party ? (const Actor*)&g_Game.members[slot] : &g_Actors[slot];
    if (!actor->header.flags) return (struct CollisionActor){0};
    return collision_motion(actor);
}

void collision_signal(unsigned slot) { ++g_Actors[slot].roll_90; }

MATCH u8 Actor_IsInRange(s32 x, s32 y, s16 z, s32 reach, Actor* actor) {
    return (u8)session_actor_overlap(x, y, z, reach, collision_motion(actor));
}

MATCH s16 Party_ClampFloorHeight(s32 x, s32 y) {
    const s16 floor = Area_HeightSample(x, y);
    return (s16)session_actor_floor((s16)COORD_INT(SELF(Actor)->pos.z), floor);
}

MATCH s8 Actor_FindInRange(s32 x, s32 y, s32 reach) {
    return (s8)session_actor_search(x, y, Party_ClampFloorHeight(x, y), reach, COLLISION_ACTOR,
                                     ACTOR_COUNT + PARTY_ACTOR_COUNT);
}

MATCH s8 Game_FindPartyMemberAt(s32 x, s32 y, s32 reach) {
    const s16 floor = Party_ClampFloorHeight(x, y);
    return (s8)session_actor_search(x, y, floor, reach, COLLISION_PARTY, g_Game.party_size);
}

MATCH s32 Area_GetActorFacingStepX(void) {
    const Actor* actor = SELF(Actor);
    const int stride = (g_Game.flags & 0x1000) ? 2 : 1;
    const s32 x = actor->pos.x.fixed + g_FacingStepOffsets[actor->direction].x * stride;
    const s32 y = actor->pos.y.fixed + g_FacingStepOffsets[actor->direction].y * stride;
    const s16 floor = Area_HeightRead(x, y);
    const int height = session_actor_floor((s16)COORD_INT(SELF(Actor)->pos.z), floor);
    if (session_actor_search(x, y, height, SELF(Actor)->voice_flags.scene_flag, COLLISION_FACING,
                             ACTOR_COUNT + PARTY_ACTOR_COUNT) < 0) return 0;
    g_Game.current->u.field.counter.unsigned_value = 3;
    SELF(Actor)->timer = 0;
    return 1;
}
