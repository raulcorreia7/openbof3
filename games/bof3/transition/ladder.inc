#include "session_formation.h"
#include "session_ladder.h"

void ladder_advance(void) { ++SELF(Actor)->vars[1]; }
void ladder_select(unsigned step) { SELF(Actor)->vars[1] = (u8)step; }
void ladder_animate(void) { Script_AnimStepLoop(); }
void ladder_change_area(void) { g_GameRequest = GAME_REQUEST_AREA_CHANGE; }
int ladder_shift(int delta) {
    Actor* actor = SELF(Actor);
    COORD_INT(actor->pos.z) = (s16)((u32)COORD_INT(actor->pos.z) + (u32)delta);
    return (s16)COORD_INT(actor->pos.z);
}
int ladder_floor(void) { return Area_HeightRead(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed); }
int ladder_target(void) {
    const struct FormationPoint origin = session_gather_state().origin;
    return Area_HeightRead(origin.x, origin.y);
}
int ladder_grip(void) { return g_AreaClimbHeightOffsets[g_Game.current->chr.character_id]; }
int ladder_fade(int delta) { return (u8)Area_StepFadeIn((s8)delta); }

void ladder_place(int down, int height, unsigned reach) {
    Actor* actor = SELF(Actor);
    COORD_INT(actor->pos.z) = (s16)height;
    if (!down && actor->direction < FACING_COUNT) {
        const u32 distance = reach * (actor->voice_flags.scene_flag + 1u);
        actor->pos.x.fixed = (s32)((u32)actor->pos.x.fixed - (u32)g_FacingOffsets[actor->direction].x * distance);
        actor->pos.y.fixed = (s32)((u32)actor->pos.y.fixed - (u32)g_FacingOffsets[actor->direction].y * distance);
    }
    Script_Request(actor->direction == (down ? FACING_RIGHT : FACING_LEFT) ? 0x3c : 0x3d);
    actor = SELF(Actor);
    if (actor->vars[2]) {
        ACTOR_BEGIN_FADE_IN();
        SELF(Actor)->header.flags &= ~ACTOR_FLAG_HIDDEN;
        ladder_select(down ? PARTY_LADDER_DOWN_STEP_WAIT_FADE_IN : PARTY_LADDER_UP_STEP_WAIT_FADE_IN);
    } else ladder_select(down ? PARTY_LADDER_DOWN_STEP_DESCEND : PARTY_LADDER_UP_STEP_CLIMB);
}

void ladder_grab(void) { Area_ClimbStartGrab(); }
void ladder_rise_begin(void) { Area_ClimbDismountBegin(); }
void ladder_clear_entry(void) {
    if (!SELF(Actor)->vars[2]) g_AreaWalkFlags &= ~AREA_WALK_ENTRY_ACTIVE;
}
int ladder_rise(void) { return (u8)Area_ClimbDismountRise(); }
int ladder_exit_begin(void) { return (u8)Area_ClimbDismountExitBegin(); }
int ladder_exit(void) { return (u8)Area_ClimbDismountExit(); }
void ladder_begin(void) {
    Area_ClimbMountApproachBegin();
    g_AreaWalkFlags |= AREA_WALK_ENTRY_ACTIVE;
}
int ladder_approach(void) { return (u8)Area_ClimbMountApproach(); }
int ladder_turn(void) { return (u8)Area_ClimbMountTurn(); }
int ladder_wait(void) { return (u8)Area_ClimbMountTurnWait(); }
int ladder_lower(void) { return (u8)Area_ClimbMountLower(); }

void ladder_delay(unsigned ticks) { SELF(Actor)->timer = (u8)ticks; }
void ladder_touch(int floor, unsigned ticks) {
    ladder_delay(ticks);
    COORD_INT(SELF(Actor)->pos.z) = (s16)floor;
    SELF(Actor)->counter = 0;
    Script_Request(SELF(Actor)->direction == FACING_RIGHT ? 7 : 1);
}
int ladder_frame_due(void) { return !--SELF(Actor)->timer; }
unsigned ladder_pose(void) {
    const int frame = ++SELF(Actor)->counter;
    Script_Request(SELF(Actor)->direction == FACING_RIGHT ? 7 - frame : 1 + frame);
    return SELF(Actor)->counter;
}
void ladder_release(void) {
    Actor* actor = SELF(Actor);
    actor->timer = actor->counter = 0;
    actor->header.mode = 1;
    ACTOR_CLEAR_STEP();
    actor->vars[0] = 0;
    actor->vars[1] = PARTY_LADDER_DOWN_STEP_APPROACH_BEGIN;
}

MATCH void Party_LadderTransitUpdate(void) {
    g_Game.current->u.field.mode.unsigned_value = 3;
    const unsigned transit = SELF(Actor)->vars[0];
    if (transit < PARTY_LADDER_TRANSIT_COUNT)
        session_ladder(transit == PARTY_LADDER_TRANSIT_DOWN, SELF(Actor)->vars[1]);
}
