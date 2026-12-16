#include "session_script_walk.h"

MATCH void Party_UpdateMoveStep(void) {
    unsigned step = SELF(Actor)->header.step;
    if (step < PARTY_MOVE_STEP_COUNT) script_move[step]();
}

MATCH void Party_FadeInUpdate(void) {
    unsigned step = SELF(Actor)->vars[0];
    if (step < PARTY_FADE_IN_STEP_COUNT) script_entry[step]();
}

MATCH void Party_ScriptWalkUpdate(void) {
    unsigned step;
    g_Game.current->status.field.flags.unsigned_value |= 4;
    step = SELF(Actor)->vars[0];
    if (step >= PARTY_SCRIPT_WALK_STEP_COUNT) return;
    script_phase[step]();
    if (SELF(Actor)->option_flags & ACTOR_OPT_WAIT_STREAM) return;
    if (SELF(Actor)->header.flags & ACTOR_FLAG_STEP_MOVE) Script_AnimStepLoop();
    else Script_AnimStepOnce();
}

static int script_walk_on_grid(void) {
    return ((SELF(Actor)->pos.x.fixed | SELF(Actor)->pos.y.fixed) & 0x7fff) == 0;
}

MATCH void Party_ScriptWalkAlign(void) {
    if (script_walk_on_grid() || (SELF(Actor)->active_flags & 0x20)) {
        Actor_ClearVelocity();
        ++SELF(Actor)->vars[0];
        Party_ScriptWalkRead();
        return;
    }
    SELF(Actor)->pos.x.fixed = script_walk_align(SELF(Actor)->pos.x.fixed);
    SELF(Actor)->pos.y.fixed = script_walk_align(SELF(Actor)->pos.y.fixed);
    COORD_INT(SELF(Actor)->pos.z) =
        Area_HeightReadStep(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed, SELF(Actor)->direction);
    Script_Request((SELF(Actor)->direction + 8) & BYTE_MASK);
    // The animation request can move the actor off the grid again.
    if (script_walk_on_grid()) Script_Request(SELF(Actor)->direction);
}

MATCH void Party_ScriptWalkRead(void) {
    u8 sel, options;
    unsigned action;
    if (g_GameState->u.field.countdown) {
        --g_GameState->u.field.countdown;
        return;
    }
    sel = Script_Run((ScriptState*)&g_GameState->u.field.flags, PSX_UNPACK_ADDR(u8, g_GameState->u.field.index));
    if (sel == GAME_NONE) return;
    options = SELF(Actor)->option_flags;
    action = script_walk_record(g_GameState->u.field.flags, options & ACTOR_OPT_NO_SCRIPT_START,
                                options & ACTOR_OPT_ROUTE_LOCKED, SELF(Actor)->timer);
    switch (action) {
    case ROUTE_FINISH:
        g_GameState->u.field.flags &= 0xf7;
        if (!(g_ScenarioState.flags_01 & SCENARIO_STATE_SCRIPT_ACTIVE)) g_GameFlags &= ~GAME_FLAG_SCRIPT_ACTIVE;
        Script_Request(SELF(Actor)->direction);
        g_Game.current->status.field.flags.unsigned_value &= 0xfb;
        Party_SetFieldFlagsByStatus();
        SELF(Actor)->header.mode = 1;
        ACTOR_CLEAR_STEP();
        SELF(Actor)->vars[0] = PARTY_SCRIPT_WALK_STEP_ALIGN;
        SELF(Actor)->vars[1] = SELF(Actor)->option_flags = SELF(Actor)->vars[3] = 0;
        return;
    case ROUTE_FACE_MESSAGE:
    case ROUTE_MESSAGE:
        if (action == ROUTE_FACE_MESSAGE) {
            SELF(Actor)->direction = sel;
            Script_Request(SELF(Actor)->direction);
        }
        SELF(Actor)->vars[0] = PARTY_SCRIPT_WALK_STEP_WAIT_MESSAGE;
        return;
    case ROUTE_FADE_OUT:
    case ROUTE_FADE_IN:
        SELF(Actor)->direction = sel;
        Actor_SetSemiTransparent();
        if (action == ROUTE_FADE_OUT)
            SELF(Actor)->tint.delta.r = SELF(Actor)->tint.delta.g = SELF(Actor)->tint.delta.b = -0x40;
        SELF(Actor)->tint.rgb.flags = 1;
        Script_Request(SELF(Actor)->direction);
        SELF(Actor)->vars[0] = action == ROUTE_FADE_OUT ? PARTY_SCRIPT_WALK_STEP_FADE_OUT : PARTY_SCRIPT_WALK_STEP_FADE_IN;
        return;
    case ROUTE_WALK:
        if (g_GameState->u.field.wait) --g_GameState->u.field.wait;
        SELF(Actor)->direction = sel;
        SELF(Actor)->vars[0] = PARTY_SCRIPT_WALK_STEP_MOVE;
        sel += 8;
        --SELF(Actor)->timer;
        Actor_MovementUpdate();
        break;
    default:
        SELF(Actor)->direction = sel;
        SELF(Actor)->vars[0] = PARTY_SCRIPT_WALK_STEP_READ;
        break;
    }
    if (!(g_Game.current->u.field.flags & 0x40)) Script_Request(sel);
}

MATCH void Party_ScriptWalkMove(void) {
    u32 saved;
    switch (script_walk_motion(SELF(Actor)->timer, g_Game.current->u.field.wait)) {
    case ROUTE_READ:
        Party_ScriptWalkRead();
        return;
    case ROUTE_REPEAT:
        saved = SELF(Actor)->vel.z;
        --g_Game.current->u.field.wait;
        Area_RunWalk();
        if (g_Game.current->u.field.flags & 0x80) SELF(Actor)->vel.z = saved;
        break;
    }
    --SELF(Actor)->timer;
    Actor_MovementUpdate();
}
