#include "session_schedule.h"

MATCH u8 Script_Run(ScriptState* state, ScriptStream base) {
    u8 facing = SELF(Actor)->direction;
    struct ActorRoute route = {state, base, &state->cursor, &state->count, 0};
    g_ScriptState = state;
    return actor_schedule_run(&route, facing);
}

int route_variable(struct ActorRoute* route) {
    u8* record = route->stream + *route->cursor;
    return (s8)g_ScriptFlowOperandHandlers[*record & 3](record);
}

int route_value(unsigned key) { return Script_ReadValue(key); }

void route_resolve(struct ActorRoute* route) {
    *route->cursor = Script_FindLabel(route->state, (u8)*route->cursor, route->stream);
}

int route_hook(struct ActorRoute* route) {
    (void)HOOK_EVENT(HOOK_SCRIPT_OPCODE, route->opcode);
    return HOOK_SCRIPT_OPCODE(route->stream, route->opcode) != 0;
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
    SELF(Actor)->pos.x.fixed = x;
    SELF(Actor)->pos.y.fixed = y;
    COORD_INT(SELF(Actor)->pos.z) = Area_HeightSample(x, y);
    return facing;
}

static void route_animate(struct ActorRoute* route) {
    u8* record = route->stream + *route->cursor;
    u8 script = record[1];
    if (route->opcode == ACTOR_SCRIPT_FLOW_RUN_TALK_SCRIPT)
        script = s_TalkMessageIds[script][g_GameState->chr.character_id];
    route->state->flags |= ACTOR_INTERACTION_SCRIPT_RUNNING;
    SELF(Actor)->option_flags |= ACTOR_OPT_ROUTE_LOCKED;
    if (record[3] & ACTOR_SCRIPT_RUN_STEP_MOVE) SELF(Actor)->header.flags |= ACTOR_FLAG_STEP_MOVE;
    else SELF(Actor)->header.flags &= ~ACTOR_FLAG_STEP_MOVE;
    SELF(Actor)->mirror = record[2];
    if (record[3] & ACTOR_SCRIPT_RUN_BEGIN) Script_Begin(script, record[4]);
    else Script_Select(script);
}

unsigned route_effect(struct ActorRoute* route, unsigned facing) {
    ScriptState* state = route->state;
    ScriptStream base = route->stream;
    switch (route->opcode & ACTOR_SCRIPT_GROUP_MASK) {
    case ACTOR_SCRIPT_GROUP_FLOW:
        switch (route->opcode) {
        case ACTOR_SCRIPT_FLOW_CALL_AREA_SCRIPT: {
            AreaLoad* area = g_AreaLoads[g_GameArea.area_id];
            ((AreaScriptCallback*)area->area_scripts)[base[state->cursor + 1]](area);
            return SELF(Actor)->direction;
        }
        case ACTOR_SCRIPT_FLOW_SHOW_BATTLERS:
            if (base[state->cursor + 1]) Party_BattlersShow();
            else Party_BattlersHide();
            break;
        case ACTOR_SCRIPT_FLOW_SET_POSITION: return route_place(route, facing);
        case ACTOR_SCRIPT_FLOW_RUN_SCRIPT:
        case ACTOR_SCRIPT_FLOW_RUN_TALK_SCRIPT: route_animate(route); break;
        }
        break;
    case ACTOR_SCRIPT_GROUP_FACE: return Script_OpsRunFace(state, base, facing);
    case ACTOR_SCRIPT_GROUP_STAGE: return Script_OpsRunStage(state, base, facing);
    case ACTOR_SCRIPT_GROUP_SPAWN: return (u8)Script_OpsRunSpawn(state, base, facing);
    case ACTOR_SCRIPT_GROUP_SOUND: Script_OpsRunSound(state, base); break;
    case ACTOR_SCRIPT_GROUP_APPEARANCE: return Script_OpsRunAppearance(state, base, facing);
    case ACTOR_SCRIPT_GROUP_WAIT: return Script_OpsRunWait(state, base, facing);
    case ACTOR_SCRIPT_GROUP_CONTROL: return Script_OpsRunControl(state, base, facing);
    case ACTOR_SCRIPT_GROUP_MOTION: return Script_OpsRunMotion(state, base, facing);
    }
    return facing;
}
