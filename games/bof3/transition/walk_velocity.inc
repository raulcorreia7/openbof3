#include "session_walk.h"

enum { WALK_DOUBLE_DURATION = 1 << 12, WALK_SCROLL_SHORT = 8, WALK_SCROLL_LONG = 4 };

static unsigned walk_rate(void) {
    const unsigned index = HOOK_VALUE(HOOK_WALK_SPEED, g_Game.current->u.field.counter.unsigned_value, AREA_WALK_ACTOR,
                                      (AREA_WALK_FREE) != 0);
    return index < ROUTE_SPEED_SCALE_COUNT ? g_RouteSpeedScale[index] : 0;
}

// A wide coordinate wraps only when projected back into the imported word.
static s32 walk_target(s32 position, s32 velocity, unsigned ticks) {
    return (s32)((u32)position + (u32)velocity * ticks);
}

static int walk_start(void) {
    const unsigned rate = walk_rate();
    const unsigned facing = SELF(Actor)->direction;
    struct WalkSpeed step = {0};
    if (rate && facing < FACING_COUNT) {
        step = session_walk_velocity(facing, rate, g_Game.flags & WALK_DOUBLE_DURATION, g_FacingOffsets[facing].x,
                                     g_FacingOffsets[facing].y);
    }
    if (!step.ticks) {
        // The caller debits its first tick unconditionally. Leave one inert tick.
        SELF(Actor)->timer = 1;
        SELF(Actor)->vel.x = SELF(Actor)->vel.y = SELF(Actor)->vel.z = 0;
        return 0;
    }
    SELF(Actor)->timer = (u8)step.ticks;
    SELF(Actor)->vel.x = step.dx;
    SELF(Actor)->vel.y = step.dy;
    const s32 x = walk_target(SELF(Actor)->pos.x.fixed, step.dx, step.ticks);
    const s32 y = walk_target(SELF(Actor)->pos.y.fixed, step.dy, step.ticks);
    s16 floor = (s16)Area_HeightReadStep(x, y, (u8)facing);
    if (g_ScratchPad.cells.bytes[0]) floor = Area_HeightRead(x, y);
    SELF(Actor)->vel.z = session_walk_rise(floor - COORD_INT(SELF(Actor)->pos.z), SELF(Actor)->timer);
    return 1;
}

MATCH void Area_SetWalkVelocity(void) {
    (void)walk_start();
}

static void walk_scroll(int moving) {
    const unsigned facing = SELF(Actor)->direction;
    g_AreaCameraSpeed = facing == FACING_UP_RIGHT || facing == FACING_DOWN_LEFT ? WALK_SCROLL_LONG : WALK_SCROLL_SHORT;
    // The camera has a separate speed hook. It sees the base speed and the
    // completed actor velocity, and may deliberately return a different rate.
    const unsigned rate = moving ? walk_rate() : 0;
    const Actor* actor = SELF(Actor);
    const unsigned ticks = rate ? actor->timer : 0;
    if (rate) g_AreaCameraSpeed *= rate;
    g_AreaCamera.scroll_x.fixed = walk_target(actor->pos.x.fixed, actor->vel.x, ticks);
    g_AreaCamera.scroll_y.fixed = walk_target(actor->pos.y.fixed, actor->vel.y, ticks);
    g_AreaCameraHeightDelta = rate ? actor->vel.z : 0;
}

MATCH void Area_ScrollUpdateWalk(void) {
    walk_scroll(1);
}

MATCH void Area_RunWalk(void) {
    const int moving = walk_start();
    const int locked = (g_Game.flags | g_Game.walk_flags) & (GAME_FLAG_SCROLL_LOCK | AREA_WALK_ENTRY_ACTIVE);
    if (session_walk_scroll(SELF(Actor)->vars[2] == 0, locked)) walk_scroll(moving);
}

MATCH void Area_CheckWalkStepHeight(void) {
    const Actor* actor = SELF(Actor);
    const s32 x = walk_target(actor->pos.x.fixed, actor->vel.x, actor->timer);
    const s32 y = walk_target(actor->pos.y.fixed, actor->vel.y, actor->timer);
    Area_HeightReadStep(x, y, actor->direction);
    if (g_ScratchPad.cells.bytes[0]) return;
    const s16 floor = Area_HeightRead(x, y);
    if (session_walk_retry(floor - COORD_INT(SELF(Actor)->pos.z))) {
        --g_Game.current->u.field.counter.unsigned_value;
        Area_RunWalk();
    }
}
