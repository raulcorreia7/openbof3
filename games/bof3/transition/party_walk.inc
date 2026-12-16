#include "session_pace.h"
#include "session_party_walk.h"

static int field_action(unsigned request);
static int walk_turning(void) { return SELF(Actor)->counter; }
static int walk_input(void) { return Game_GetInput() & BYTE_MASK; }
static int walk_observe(void) { return g_Game.members[0].header.mode == FIELD_TASK_MODE_PERSONAL_ACTION; }
static int walk_idle(void) { return Area_TryFollowerIdleAction() & BYTE_MASK; }

static s32 walk_ahead(s32 position, s32 velocity, u8 ticks) {
    return (s32)((u32)position + (u32)velocity * ticks);
}

static int walk_marker_cell(void) {
    const Actor* actor = SELF(Actor);
    const s32 x = walk_ahead(actor->pos.x.fixed, actor->vel.x, actor->timer);
    const s32 y = walk_ahead(actor->pos.y.fixed, actor->vel.y, actor->timer);
    return Area_CellGetCode(x >> 16, y >> 16) & BYTE_MASK;
}

static void walk_world_marker(void) {
    const unsigned marker = AREA_WALK_TRANSITION | 0x2000;
    if (g_Game.walk_flags & marker) {
        Actor* actor = SELF(Actor);
        actor->vars[3] = (s32)((u32)actor->vars[3] - 1u);
        if (party_walk_clear_marker(actor->vars[3], walk_marker_cell)) {
            session_steps_set(0);
            g_AreaWalkFlags &= ~marker;
            Area_EncounterRollThreshold(0U);
        }
    } else if (Area_EncounterCanStart() & BYTE_MASK) {
        Game_SetBattlefieldEntry();
        g_GameEntryPosX = TO_COORD(25);
        g_GameEntryPosY = TO_COORD(25);
        g_GameEntryFacing = FACING_DOWN_RIGHT;
        SELF(Actor)->vars[3] = party_walk_marker_steps();
        g_Game.walk_flags |= AREA_WALK_TRANSITION;
    }
}

static void walk_first_tick(int follower) {
    if (follower) {
        if (!(g_SaveData.characters[g_Game.current->character_index].status & STATUS_CONFUSED))
            g_Game.current->u.field.step.value = 0;
        Area_SetWalkVelocity();
        Area_CheckWalkStepHeight();
        Script_Request((SELF(Actor)->direction + 8) & BYTE_MASK);
        if (g_Game.current->chr.character_id == CHAR_ID_GARR) {
            const Actor* actor = SELF(Actor);
            Area_HeightRead(walk_ahead(actor->pos.x.fixed, actor->vel.x, actor->timer),
                            walk_ahead(actor->pos.y.fixed, actor->vel.y, actor->timer));
        }
    } else {
        SELF(Actor)->param.value = 0;
        Party_UpdateWalkSpeed();
        Area_RunWalk();
        Area_CheckWalkStepHeight();
        SELF(Actor)->param.value = 0;
        if (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) walk_world_marker();
        Actor_RequestRoute((SELF(Actor)->direction + 8) & BYTE_MASK);
    }
    --SELF(Actor)->timer;
    field_begin_walk();
    g_Game.current->u.field.mode.value = 1;
    SELF(Actor)->header.step = follower ? PARTY_FOLLOWER_STEP_IDLE_ACTOR_TIMER : 2;
}

static void walk_transit(unsigned action) {
    g_Game.current->u.field.counter.unsigned_value = action == WALK_PASSAGE ? 2 : FIELD_WALK_RATE;
    Script_Request(SELF(Actor)->direction);
    Actor* actor = SELF(Actor);
    if (action == WALK_CLIMB) {
        g_Game.current->u.field.mode.value = 3;
        actor->header.mode = FIELD_TASK_MODE_CLIMB;
        actor->header.step = party_walk_ascending(actor->direction) ? 0 : 1;
        return;
    }
    actor->header.mode = 2;
    if (action == WALK_JUMP) {
        g_Game.current->u.field.mode.value = 4;
        actor->header.step = PARTY_MOVE_STEP_JUMP;
        return;
    }
    if (action == WALK_LADDER) {
        actor->header.step = PARTY_MOVE_STEP_LADDER_TRANSIT;
        actor->vars[0] = party_walk_ascending(actor->direction) ? PARTY_LADDER_TRANSIT_UP : PARTY_LADDER_TRANSIT_DOWN;
        g_Game.current->u.field.mode.value = 3;
        g_AreaWalkFlags |= 0x80;
    } else {
        actor->header.step = PARTY_MOVE_STEP_WALK_TRANSIT;
        g_Game.current->u.field.mode.value = 2;
        g_AreaWalkFlags |= 0x100;
    }
    g_Game.current->status.field.flags.unsigned_value |= 2;
}

static void walk_attempt(int follower, unsigned result) {
    const unsigned action = party_walk_move(follower, result & BYTE_MASK);
    switch (action) {
    case WALK_ADVANCE:
        if (!(Area_GetActorFacingStepX() & BYTE_MASK)) {
            walk_first_tick(follower);
            return;
        }
        if (follower) {
            Script_Request(SELF(Actor)->direction);
            SELF(Actor)->header.step = PARTY_FOLLOWER_STEP_WALK;
            return;
        }
        g_Game.current->u.field.mode.value = 0;
        Actor_RequestRoute(SELF(Actor)->direction);
        break;
    case WALK_BLOCKED:
    case WALK_INTERRUPTED:
        if (follower) {
            if (action == WALK_INTERRUPTED) return;
            Actor_ClearVelocity();
            Script_Request(SELF(Actor)->direction);
            g_Game.current->u.field.mode.value = 0;
            SELF(Actor)->header.step = PARTY_FOLLOWER_STEP_WALK;
            return;
        }
        if (action == WALK_BLOCKED && (Game_RequestRockKick(g_Game.current->u.field.counter.unsigned_value) & BYTE_MASK))
            return;
        g_Game.current->u.field.mode.value = 0;
        g_Game.current->u.field.counter.unsigned_value = FIELD_WALK_RATE;
        SELF(Actor)->timer = 0;
        if (action == WALK_INTERRUPTED) SELF(Actor)->param.value = 0;
        Actor_RequestRoute(SELF(Actor)->direction);
        g_Game.current->u.field.mode.value = 0;
        if (action == WALK_INTERRUPTED) return;
        break;
    case WALK_LADDER:
    case WALK_PASSAGE:
    case WALK_JUMP:
    case WALK_CLIMB:
        walk_transit(action);
        return;
    default:
        return;
    }
    SELF(Actor)->header.step = 1;
    Game_RequestGarrPush();
}

MATCH void Party_LeaderWalk(void) {
    const int locked = GAME_SCRIPT_ACTIVE() || (g_AreaWalkFlags & AREA_WALK_ENTRY_PENDING);
    switch (party_walk_leader(locked, field_action, walk_turning, walk_input)) {
    case WALK_TURN:
        --SELF(Actor)->counter;
        break;
    case WALK_RELEASE:
        Actor_RequestRoute(SELF(Actor)->direction);
        g_Game.current->u.field.counter.unsigned_value = FIELD_WALK_RATE;
        g_Game.current->u.field.mode.value = 0;
        Actor_ClearVelocity();
        SELF(Actor)->option_flags = 0;
        SELF(Actor)->timer = 0;
        SELF(Actor)->param.value = 0;
        g_AreaCameraSpeed = 0;
        g_AreaCameraHeightDelta = 0;
        SELF(Actor)->header.step = 0;
        break;
    case WALK_TRY_STEP:
        walk_attempt(0, Actor_StepWalk());
        break;
    }
}

MATCH void Party_FollowerWalk(void) {
    const unsigned flags = g_Game.walk_flags;
    switch (party_walk_follower(g_GameRequest == GAME_REQUEST_SCENE_CAMERA, flags & AREA_WALK_TRANSITION,
                              flags & (AREA_WALK_LEADER_SWITCH_ACTIVE | AREA_WALK_MENU_ACTIVE),
                              field_action, walk_observe, walk_idle)) {
    case WALK_CAMERA:
        SELF(Actor)->header.mode = 0xE;
        SELF(Actor)->header.step = 0;
        break;
    case WALK_GATHER:
        SELF(Actor)->header.mode = 5;
        SELF(Actor)->header.step = PARTY_FOLLOWER_STEP_WALK;
        SELF(Actor)->param.value = 0;
        break;
    case WALK_OBSERVE:
        Script_Request(SELF(Actor)->direction);
        SELF(Actor)->header.mode = 7;
        SELF(Actor)->header.step = 0;
        break;
    case WALK_TRY_STEP:
        walk_attempt(1, Area_UpdateFollowerFollow());
        break;
    }
}
