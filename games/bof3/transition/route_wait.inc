#include "engine/party/party/session_field.h"

MATCH void Actor_RunRouteWait(Actor* record) {
    struct FieldStride timer = session_route_wait(record->timer_75);
    if (timer.end) {
        SELF(Actor)->header.mode = SELF(Actor)->vars[0];
        return;
    }
    record->timer_75 = (u8)timer.remaining;
    record->interaction_flags |= ACTOR_INTERACTION_SCRIPT_REQUEST;
}

MATCH void Actor_StartRouteWait(void* unused) {
    SELF(Actor)->vars[0] = SELF(Actor)->header.mode;
    SELF(Actor)->header.mode = ACTOR_MODE_ROUTE_WAIT;
}

MATCH void Actor_DispatchMode(s32 mode_index) {
    unsigned slot = mode_index & BYTE_MASK;
    if (slot < ACTOR_MODE_COUNT && g_ActorModeHandlers[slot]) g_ActorModeHandlers[slot](g_CurrentActor);
}

static int route_probe_aside(Actor* entity) {
    unsigned i;
    for (i = 0; i < ENTITY_ROUTE_DIR_COUNT; ++i) {
        unsigned facing = g_Game.members[0].facing & 7;
        int direction = session_route_alternative(facing, route_directions[facing], ENTITY_ROUTE_DIR_COUNT, i);
        if (direction < 0) continue;
        SELF(Actor)->direction = (u8)direction;
        if ((Actor_IsAheadBlocked(entity) & BYTE_MASK) != 0) continue;
        if ((SELF(Actor)->header.mode == ACTOR_MODE_WANDER_HOME || SELF(Actor)->vars[0] == ACTOR_MODE_WANDER_HOME) &&
            (Actor_IsAheadInHomeBox(entity) & BYTE_MASK) == 0) continue;
        return 1;
    }
    return 0;
}

MATCH void Actor_TryStepAside(Actor* entity) {
    s32 mode = entity->move_mode;
    u8 saved;
    int clear;
    entity->roll_90 = 0;
    if (!mode || SELF(Actor)->header.mode == ACTOR_MODE_REQUEST_SCRIPT ||
        SELF(Actor)->header.mode == ACTOR_MODE_ROUTE || SELF(Actor)->vars[0] == ACTOR_MODE_ROUTE) return;
    Actor_PaceFree(entity, g_RouteSpeedScale[mode], 2);
    saved = SELF(Actor)->direction;
    clear = route_probe_aside(entity);
    switch (session_route_respond(clear, SELF(Actor)->timer, entity->timer_75, SELF(Actor)->vars[0] == ACTOR_MODE_ROUTE)) {
    case ROUTE_BLOCKED:
        SELF(Actor)->direction = saved & 7;
        SELF(Actor)->timer = 0;
        return;
    case ROUTE_RESTORE:
        SELF(Actor)->direction = saved;
        return;
    case ROUTE_RESUME:
        entity->timer_75 = 0;
        SELF(Actor)->header.mode = SELF(Actor)->vars[0];
        break;
    }
    Area_MoveActorRoute((ScriptState*)&entity->interaction_flags, SELF(Actor)->direction);
    SELF(Actor)->direction |= 8;
    if (!(SELF(Actor)->option_flags & ACTOR_OPT_ROUTE_LOCKED)) entity->interaction_flags |= ACTOR_INTERACTION_MOVING;
}

MATCH u8 Actor_FindFreeFacing(Actor* entity) {
    u8 saved = SELF(Actor)->direction & 7;
    unsigned i;
    for (i = 0; i < ENTITY_ROUTE_DIR_COUNT; ++i) {
        if ((Actor_IsAheadBlocked(entity) & BYTE_MASK) == 0) break;
        SELF(Actor)->direction = (u8)session_route_rotate(SELF(Actor)->direction & 7);
    }
    if (saved != SELF(Actor)->direction) entity->interaction_flags |= ACTOR_INTERACTION_MOVING;
    return i < ENTITY_ROUTE_DIR_COUNT ? SELF(Actor)->direction & 7 : GAME_NONE;
}

MATCH void Actor_SyncRouteMovingState(Actor* entity, u8 route_flag) {
    int slope = SELF(Actor)->vars[3] == 0x0A;
    int walking = SELF(Actor)->timer != 0;
    int moving = slope && walking && (GAME_WORK_AREA_PTR->interaction_flags & ACTOR_INTERACTION_MOVING);
    int locked = SELF(Actor)->option_flags & ACTOR_OPT_ROUTE_LOCKED;
    u8 direction = walking ? SELF(Actor)->direction | 8 : SELF(Actor)->direction & 7;
    u8* flag = &g_ScratchPad.cells.bytes[3];
    struct RouteUpdate change = session_route_sync(slope, walking, moving, locked, *flag == GAME_NONE,
                                                   route_flag == direction);
    if (!change.changed) return;
    if (change.slope) Actor_StartSlopeTurnRamp(entity, SELF(Actor)->direction & 7);
    if (change.orient) SELF(Actor)->direction = direction;
    if (change.moving) entity->interaction_flags |= ACTOR_INTERACTION_MOVING;
    else entity->interaction_flags &= ~ACTOR_INTERACTION_MOVING;
    if (change.reset) *flag = 0;
}
