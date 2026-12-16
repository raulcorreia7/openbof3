#include "session_arrival.h"

static void transit_enter(void) {
    const unsigned direction = SELF(Actor)->direction;
    if (direction >= FACING_COUNT) return;
    const struct WalkEntrance start = session_walk_entrance(
        SELF(Actor)->voice_flags.scene_flag, g_FacingOffsets[direction].x, g_FacingOffsets[direction].y);
    SELF(Actor)->pos.x.fixed -= start.dx;
    SELF(Actor)->pos.y.fixed -= start.dy;
    SELF(Actor)->counter = (u8)start.delay;
    SELF(Actor)->timer = 0;
    COORD_INT(SELF(Actor)->pos.z) = Area_HeightRead(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed);
    g_Game.current->u.field.counter.unsigned_value = 2;
    Script_Request(SELF(Actor)->direction + 8);
    if (SELF(Actor)->vars[2]) {
        ACTOR_BEGIN_FADE_IN();
        SELF(Actor)->header.flags &= ~ACTOR_FLAG_HIDDEN;
        SELF(Actor)->vars[0] = PARTY_WALK_TRANSIT_STEP_ENTER_FADE_WAIT;
    } else {
        SELF(Actor)->vars[0] = PARTY_WALK_TRANSIT_STEP_ENTER;
    }
}

static void transit_walk(int leaving) {
    if (!SELF(Actor)->timer) {
        const struct WalkBoundary next = session_walk_boundary(leaving, SELF(Actor)->counter);
        SELF(Actor)->counter = (u8)next.counter;
        if (next.change) g_GameRequest = GAME_REQUEST_AREA_CHANGE;
        if (next.arrived) {
            if (!SELF(Actor)->vars[2]) g_AreaWalkFlags &= ~AREA_WALK_ENTRY_ACTIVE;
            g_Game.current->u.field.counter.value = 3;
            SELF(Actor)->vel.x = SELF(Actor)->vel.y = 0;
            g_Game.current->u.field.mode.unsigned_value = 0;
            SELF(Actor)->header.mode = 1;
            ACTOR_CLEAR_STEP();
            SELF(Actor)->vars[0] = PARTY_WALK_TRANSIT_STEP_EXIT_BEGIN;
            Script_Request(SELF(Actor)->direction);
            return;
        }
        Area_RunWalk();
    }
    --SELF(Actor)->timer;
    Actor_MovementUpdate();
    Script_AnimStepLoop();
}

MATCH void Party_WalkTransitUpdate(void) {
    g_Game.current->u.field.mode.unsigned_value = 2;
    switch (SELF(Actor)->vars[0]) {
    case PARTY_WALK_TRANSIT_STEP_EXIT_BEGIN:
        g_AreaWalkFlags |= AREA_WALK_ENTRY_ACTIVE;
        Script_Request(SELF(Actor)->direction + 8);
        SELF(Actor)->timer = SELF(Actor)->counter = 0;
        ++SELF(Actor)->vars[0];
        break;
    case PARTY_WALK_TRANSIT_STEP_EXIT:
        transit_walk(1);
        break;
    case PARTY_WALK_TRANSIT_STEP_ENTER_BEGIN:
        transit_enter();
        break;
    case PARTY_WALK_TRANSIT_STEP_ENTER_FADE_WAIT:
        if (Area_StepFadeIn(8) & BYTE_MASK) ++SELF(Actor)->vars[0];
        break;
    case PARTY_WALK_TRANSIT_STEP_ENTER:
        transit_walk(0);
        break;
    }
}
