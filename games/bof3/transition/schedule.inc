#include "session_schedule.h"

MATCH u8 Script_Run(ScriptState* state, ScriptStream base) {
    struct ActorRoute route = {state, base, &state->cursor, &state->count, 0, s_ActorScriptLengths, ACTOR_MODE_ATTACH,
                               SELF(Actor)};
    u8 facing = route.actor->direction;
    g_ScriptState = state;
    return actor_schedule_run(&route, facing);
}

int route_variable(struct ActorRoute* route) {
    u8* record = route->stream + *route->cursor;
    return (s8)g_ScriptFlowOperandHandlers[*record & 3](record);
}

int route_value(unsigned key) { return Script_ReadValue(key); }

// Native hooks, script selection and area callbacks may retarget the work pointer.
static void route_sync_actor(struct ActorRoute* route) { route->actor = SELF(Actor); }

void route_turn(struct ActorRoute* route, int x, int y, int z, int frames) {
    u8 slot = g_CurrentActor - g_PartyActors;
    if (slot >= 5) slot = 4;
    g_ScratchPad.cells.bytes[1] = slot;
    if (frames) {
        g_ActorTurnRamps[slot].frames_z = g_ActorTurnRamps[slot].frames_xy = frames;
        g_ActorTurnRamps[slot].delta.z = z;
        g_ActorTurnRamps[slot].delta.y = y;
        g_ActorTurnRamps[slot].delta.x = x;
    } else {
        route->actor->angle.z = z;
        route->actor->angle.y = y;
        route->actor->angle.x = x;
    }
    route->state->flags |= ACTOR_INTERACTION_MOVING;
}

int route_cue_frame(struct ActorRoute* route, unsigned* current, unsigned* previous) {
    if (g_GameRequest == GAME_REQUEST_BATTLE) return 0;
    *current = g_ScratchPad.cells.halves[0] = Actor_ReadState();
    *previous = route->actor->script_pc;
    return 1;
}

void route_play(unsigned cue, unsigned range) { Actor_PlayCueByDistance(cue, range); }

unsigned route_direction(struct ActorRoute* route) { return route->actor->direction; }

void route_orient(struct ActorRoute* route, unsigned direction) { route->actor->direction = direction; }

static void route_lock(struct ActorRoute* route) {
    route->state->flags |= ACTOR_INTERACTION_SCRIPT_RUNNING;
    route->actor->option_flags |= ACTOR_OPT_ROUTE_LOCKED;
}

unsigned route_select(struct ActorRoute* route, unsigned script) {
    route_lock(route);
    Script_Select(script);
    route_sync_actor(route);
    return route->actor->direction;
}

void route_claim(struct ActorRoute* route, unsigned kind, int velocity, int selection) {
    route->actor->param.value = Actor_ClaimSlot(kind, velocity, selection, (s16)route->actor->screen_x,
                                                route->actor->screen_y);
}

void route_spawn(struct ActorRoute* route, unsigned kind, int velocity, int selection) {
    route->actor->param.value = Actor_SpawnAt(kind, velocity, selection, route->actor->pos.x.fixed,
                                              route->actor->pos.y.fixed, route->actor->pos.z.fixed);
}

int route_helper_active(struct ActorRoute* route) {
    return ACTOR_IN_USE(g_SpawnedActors[route->actor->param.actor_slot]);
}

int route_hook(struct ActorRoute* route) {
    (void)HOOK_EVENT(HOOK_SCRIPT_OPCODE, route->opcode);
    if (HOOK_SCRIPT_OPCODE(route->stream, route->opcode)) return 1;
    route_sync_actor(route);
    return 0;
}

int route_busy(struct ActorRoute* route) {
    switch (route->stream[*route->cursor]) {
    case ACTOR_SCRIPT_WAIT_WAIT_MESSAGE: return g_GameRequest == GAME_REQUEST_MESSAGE;
    case ACTOR_SCRIPT_WAIT_WAIT_BATTLE: return g_GameRequest == GAME_REQUEST_BATTLE;
    case ACTOR_SCRIPT_WAIT_WAIT_WINDOW_EFFECT: return WINDOW_EFFECT_BUSY();
    case ACTOR_SCRIPT_WAIT_WAIT_PARTY_SLOT_MOVE: {
        u8 slot = g_CurrentActor - g_PartyActors;
        g_ScratchPad.cells.bytes[1] = slot;
        return slot < 4 && g_ActorTurnRamps[slot].frames_z + g_ActorTurnRamps[slot].frames_xy != 0;
    }
    default: return 0;
    }
}

void route_walk(struct ActorRoute* route, unsigned facing, unsigned steps) {
    route->state->steps = steps;
    if (!steps) return;
    if (Actor_GetOwner() == 2) Area_SetFacingOffsetX(facing);
    else Area_MoveActorRoute(route->state, facing);
}

void route_wait(struct ActorRoute* route, unsigned delay) {
    route->state->wait_timer = HOOK_ROUTE_WAIT(delay);
}

static u8 route_place(struct ActorRoute* route, u8 facing) {
    int camera = Actor_GetOwner() == 2;
    u8* record = route->stream + *route->cursor;
    s32 x = (record[1] << 16) | ((record[2] != 0) << 15);
    s32 y = (record[3] << 16) | ((record[4] != 0) << 15);
    if (camera) {
        g_PartyPos.x.fixed = x;
        g_PartyPos.y.fixed = y;
        g_ScrollHeight = Area_HeightSample(x, y);
        return ACTOR_SCRIPT_NO_FACING;
    }
    route->actor->pos.x.fixed = x;
    route->actor->pos.y.fixed = y;
    COORD_INT(route->actor->pos.z) = Area_HeightSample(x, y);
    return facing;
}

static void route_animate(struct ActorRoute* route) {
    u8* record = route->stream + *route->cursor;
    u8 script = record[1];
    if (route->opcode == ACTOR_SCRIPT_FLOW_RUN_TALK_SCRIPT)
        script = s_TalkMessageIds[script][g_GameState->chr.character_id];
    route_lock(route);
    if (record[3] & ACTOR_SCRIPT_RUN_STEP_MOVE) route->actor->header.flags |= ACTOR_FLAG_STEP_MOVE;
    else route->actor->header.flags &= ~ACTOR_FLAG_STEP_MOVE;
    route->actor->mirror = record[2];
    if (record[3] & ACTOR_SCRIPT_RUN_BEGIN) Script_Begin(script, record[4]);
    else Script_Select(script);
    route_sync_actor(route);
}

static u8 route_call_area(struct ActorRoute* route) {
    AreaLoad* area = g_AreaLoads[g_GameArea.area_id];
    ((AreaScriptCallback*)area->area_scripts)[route->stream[*route->cursor + 1]](area);
    route_sync_actor(route);
    return route->actor->direction;
}

static u8 route_camera_effect(struct ActorRoute* route, u8 facing) {
    switch (route->stream[*route->cursor]) {
    case ACTOR_SCRIPT_WAIT_SNAP_PARTY_TO_SCROLL:
        g_PartyPos.x.fixed = g_AreaScrollTargetX;
        g_PartyPos.y.fixed = g_AreaScrollTargetY;
        g_ScrollHeight = Area_HeightSample(g_PartyPos.x.fixed, g_PartyPos.y.fixed);
        break;
    case ACTOR_SCRIPT_WAIT_TOGGLE_ROUTE_STEP:
        route->actor->option_flags ^= ACTOR_OPT_ROUTE_STEP;
        route->actor->scale_flag = !(route->actor->option_flags & ACTOR_OPT_ROUTE_STEP);
        break;
    case ACTOR_SCRIPT_WAIT_TOGGLE_NO_TARGET:
        route->actor->option_flags ^= ACTOR_OPT_NO_TARGET;
        break;
    case ACTOR_SCRIPT_WAIT_TOGGLE_PARTY_SLOT: {
        u8 slot = g_CurrentActor - g_PartyActors;
        if ((s8)slot < 0) slot = 4;
        g_ScratchPad.cells.bytes[1] = slot;
        g_ActorTurnRamps[slot].flags ^= 1;
        break;
    }
    case ACTOR_SCRIPT_WAIT_SET_UNK_06:
        route->state->callback_index = route->stream[*route->cursor + 1];
        break;
    case ACTOR_SCRIPT_WAIT_UNLOCK_SCROLL:
        g_GameFlags &= ~GAME_FLAG_SCROLL_LOCK;
        route->state->flags |= ACTOR_INTERACTION_MOVING;
        break;
    case ACTOR_SCRIPT_WAIT_MOVE_AND_SET_CELL_PALETTE:
        Actor_ApplyVelocity();
        COORD_INT(route->actor->pos.z) = Area_HeightSample(route->actor->pos.x.fixed, route->actor->pos.y.fixed);
        /* fallthrough */
    case ACTOR_SCRIPT_WAIT_SET_CELL_PALETTE:
        Area_CellSetPalette(COORD_INT(route->actor->pos.x), COORD_INT(route->actor->pos.y));
        break;
    case ACTOR_SCRIPT_WAIT_CLEAR_CELL_PALETTE:
        Area_CellClearPalette(COORD_INT(route->actor->pos.x), COORD_INT(route->actor->pos.y));
        break;
    case ACTOR_SCRIPT_WAIT_CALL_AREA_SCRIPT:
        return route_call_area(route);
    }
    return facing;
}

unsigned route_effect(struct ActorRoute* route, unsigned facing) {
    ScriptState* state = route->state;
    ScriptStream base = route->stream;
    switch (route->opcode & ACTOR_SCRIPT_GROUP_MASK) {
    case ACTOR_SCRIPT_GROUP_FLOW:
        switch (route->opcode) {
        case ACTOR_SCRIPT_FLOW_CALL_AREA_SCRIPT: return route_call_area(route);
        case ACTOR_SCRIPT_FLOW_SHOW_BATTLERS:
            if (base[state->cursor + 1]) Party_BattlersShow();
            else Party_BattlersHide();
            break;
        case ACTOR_SCRIPT_FLOW_SET_POSITION: return route_place(route, facing);
        case ACTOR_SCRIPT_FLOW_RUN_SCRIPT:
        case ACTOR_SCRIPT_FLOW_RUN_TALK_SCRIPT: route_animate(route); break;
        }
        break;
    case ACTOR_SCRIPT_GROUP_STAGE: return Script_OpsRunStage(state, base, facing);
    case ACTOR_SCRIPT_GROUP_SOUND: Script_OpsRunSound(state, base); break;
    case ACTOR_SCRIPT_GROUP_APPEARANCE: return Script_OpsRunAppearance(state, base, facing);
    case ACTOR_SCRIPT_GROUP_WAIT: return route_camera_effect(route, facing);
    case ACTOR_SCRIPT_GROUP_CONTROL: return Script_OpsRunControl(state, base, facing);
    case ACTOR_SCRIPT_GROUP_MOTION: return Script_OpsRunMotion(state, base, facing);
    }
    return facing;
}
