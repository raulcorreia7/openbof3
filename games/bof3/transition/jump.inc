#include "session_jump.h"

static void jump_pose(unsigned base) {
    Script_Request(base + (SELF(Actor)->direction != FACING_RIGHT));
}

void jump_begin(unsigned grade) {
    jump_pose(0x38);
    g_Game.current->u.field.counter.unsigned_value = (u8)grade;
    SELF(Actor)->vars[0] = PARTY_JUMP_STEP_LAUNCH;
}
int jump_animation(void) { return (u8)Script_AnimStepOnce(); }

struct JumpApproach jump_approach(void) {
    const unsigned grade = g_Game.current->u.field.counter.unsigned_value;
    const Actor* actor = SELF(Actor);
    const unsigned facing = actor->direction;
    if (grade >= ROUTE_SPEED_SCALE_COUNT || facing >= FACING_COUNT) return (struct JumpApproach){0};
    return (struct JumpApproach){g_FacingOffsets[facing].x, g_FacingOffsets[facing].y, g_RouteSpeedScale[grade],
                                 actor->voice_flags.scene_flag + 1u};
}

void jump_advance(void) {
    SELF(Actor)->vel.z += SELF(Actor)->gravity;
    Actor_MovementUpdate();
}

void jump_launch(int dx, int dy, int rise, int gravity, unsigned ticks, unsigned speed) {
    Actor* actor = SELF(Actor);
    actor->timer = (u8)ticks;
    actor->vel.x = dx;
    actor->vel.y = dy;
    actor->vel.z = rise;
    actor->gravity = gravity;
    if (!actor->vars[2]) {
        g_AreaScrollTargetX = (s32)((u32)actor->pos.x.fixed + (u32)dx * actor->timer);
        g_AreaScrollTargetY = (s32)((u32)actor->pos.y.fixed + (u32)dy * actor->timer);
        g_AreaCameraSpeed = (s16)speed;
    }
    jump_pose(0x3a);
    SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 4));
    SELF(Actor)->timer--;
    jump_advance();
    SELF(Actor)->vars[0] = PARTY_JUMP_STEP_TRAVEL;
}

void jump_travel(int drop, unsigned ticks) {
    Actor* actor = SELF(Actor);
    if (drop) {
        actor->vel.x = actor->vel.y = 0;
        actor->vars[0] = PARTY_JUMP_STEP_FALL;
    } else actor->timer = (u8)ticks;
    jump_advance();
}

struct JumpHeight jump_height(void) {
    const s16 floor = (s16)Area_HeightRead(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed);
    return (struct JumpHeight){(s16)COORD_INT(SELF(Actor)->pos.z), floor, SELF(Actor)->vel.z};
}
void jump_land(int floor, int hard) {
    COORD_INT(SELF(Actor)->pos.z) = (s16)floor;
    if (hard) Script_Request((SELF(Actor)->direction >> 1) + 0x34);
    else jump_pose(0x38);
    SELF(Actor)->vel.z = 0;
    SELF(Actor)->gravity = 0;
    SELF(Actor)->vars[0] = PARTY_JUMP_STEP_LAND;
}
void jump_animate(int respect_lock) {
    if (!SELF(Actor)->vars[2] && (!respect_lock ||
        !((g_Game.flags | g_Game.walk_flags) & (GAME_FLAG_SCROLL_LOCK | AREA_WALK_ENTRY_ACTIVE))))
        Area_ScrollAdvance((s16)COORD_INT(SELF(Actor)->pos.z));
    Script_AnimStepLoop();
}
int jump_walk(void) { return (u8)Party_StartCellWalk(); }
void jump_release(void) {
    Script_Request(SELF(Actor)->direction);
    g_Game.current->u.field.mode.unsigned_value = 0;
    SELF(Actor)->header.mode = 1;
    ACTOR_CLEAR_STEP();
    SELF(Actor)->vars[0] = PARTY_JUMP_STEP_START;
}

MATCH void Party_JumpUpdate(void) { session_jump(SELF(Actor)->vars[0], SELF(Actor)->timer); }
