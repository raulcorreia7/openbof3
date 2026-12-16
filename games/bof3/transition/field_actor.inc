#include "session_actor.h"

// Bind a task only when the callback belongs to one of the imported party
// positions. Scene actors using the same handler retain their own storage.
static unsigned field_position(void) {
    unsigned slot;
    for (slot = 0; slot < PARTY_SLOT_COUNT; ++slot) {
        if (SELF(void) == (void*)&g_Game.members[slot]) break;
    }
    return slot;
}

static void field_resume(int follower, unsigned slot) {
    Actor* actor;
    struct FieldPhase phase;
    if (slot >= PARTY_SLOT_COUNT || SELF(void) != (void*)&g_Game.members[slot]) return;
    actor = SELF(Actor);
    phase = session_field_resume(slot, g_Game.members[slot].character_index, follower,
                                 (struct FieldPhase){actor->header.mode, actor->header.step, actor->direction,
                                                     actor->pos.x.fixed, actor->pos.y.fixed, actor->pos.z.fixed});
    actor->header.mode = (u8)phase.mode;
    actor->header.step = (u8)phase.step;
    actor->direction = (u8)phase.facing;
    actor->pos.x.fixed = phase.x;
    actor->pos.y.fixed = phase.y;
    actor->pos.z.fixed = phase.z;
}

static void field_update_party(int follower) {
    unsigned slot;
    Party_RestoreFlashPalette();
    if (!follower) {
        const u8 ticks = g_GameActionCooldown;
        if (ticks) g_GameActionCooldown = ticks - 1;
        Party_ReadFieldInput();
    }
    slot = field_position();
    field_resume(follower, slot);
    field_mode_dispatch(follower, SELF(Actor)->header.mode);
    // A handler may yield or change the active actor. Reacquire both owners.
    field_resume(follower, slot);
}

MATCH void Party_UpdateLeader(void) { field_update_party(0); }
MATCH void Party_UpdateFollower(void) { field_update_party(1); }

static void field_start_party(int follower) {
    Actor* actor;
    s16 height;
    Actor_ClearVelocity();
    actor = SELF(Actor);
    actor->args[0] = actor->args[1] = 0;
    actor->gravity = actor->option_flags = 0;
    actor->vars[3] = follower ? actor->vars[2] - 1 : 0;
    if (!follower) {
        actor->timer = actor->counter = actor->param.value = 0;
    }
    height = Area_HeightRead(actor->pos.x.fixed, actor->pos.y.fixed);
    actor = SELF(Actor);
    COORD_INT(actor->pos.z) = height;
    g_Game.current->u.field.counter.value = FIELD_WALK_RATE;
    g_Game.current->u.field.mode.value = g_Game.current->u.field.step.value = 0;
    if (follower) {
        actor->tint.rgb.r = actor->tint.rgb.g = actor->tint.rgb.b = 0;
        actor->tint.rgb.flags = 2;
        Script_Select(actor->direction);
        ++SELF(Actor)->header.mode;
    } else {
        enum { FIELD_HIDDEN_MODE = 12, FIELD_DESERT_MODE = 13 };
        g_Game.current->status.field.flags.value = 0;
        actor->script_record = GAME_NONE;
        switch (session_field_entry(g_GameArea.request_flags & AREA_LOAD_FLAG_NO_ACTOR_SCRIPT,
                                    LOHU(g_GameArea.area_id) == AREA_ID_DESERT_OF_DEATH_MAP)) {
        case FIELD_ENTRY_HIDDEN:
            actor->header.flags |= ACTOR_FLAG_HIDDEN;
            actor->header.mode = FIELD_HIDDEN_MODE;
            break;
        case FIELD_ENTRY_DESERT:
            actor->header.flags |= ACTOR_FLAG_HIDDEN;
            actor->header.mode = FIELD_DESERT_MODE;
            break;
        default:
            Actor_RequestRoute(actor->direction);
            ++SELF(Actor)->header.mode;
            break;
        }
    }
    ACTOR_CLEAR_STEP();
}

MATCH void Party_LeaderStart(void) { field_start_party(0); }
MATCH void Party_FollowerStart(void) { field_start_party(1); }

MATCH void Party_LeaderRun(void) {
    field_step_dispatch(0, SELF(Actor)->header.step);
    Script_AnimStepLoop();
}

MATCH void Party_FollowerRun(void) {
    field_step_dispatch(1, SELF(Actor)->header.step);
    Script_AnimStepLoop();
}

static int field_action(unsigned request) {
    switch (request) {
    case FIELD_HEAVY: return Party_TestFloorDamageHeavy(1) & BYTE_MASK;
    case FIELD_MEDIUM: return Party_TestFloorDamageMedium(1) & BYTE_MASK;
    case FIELD_IDLE: return Area_TryLeaderIdleAction() & BYTE_MASK;
    case FIELD_MAP: return Game_WorldMapRequest() & BYTE_MASK;
    case FIELD_INTERACT: return Game_RequestInteract() & BYTE_MASK;
    case FIELD_SWITCH: return Game_LeaderSwitchRequest() & BYTE_MASK;
    case FIELD_MENU: return Game_MenuRequestField() & BYTE_MASK;
    case FIELD_PERSONAL: return Game_RequestPersonalAction() & BYTE_MASK;
    case FIELD_LOOK: return Game_CameraLookRequest() & BYTE_MASK;
    case FIELD_SCENE: return Game_SceneCameraRequest() & BYTE_MASK;
    default: return 0;
    }
}

static int field_held(void) { return g_Game.input != 0; }
static int field_confused(void) {
    const unsigned slot = g_Game.current->character_index;
    return slot < ARRAY_COUNT(g_SaveData.characters) && (g_SaveData.characters[slot].status & STATUS_CONFUSED);
}
static void field_reset_idle(void) { g_Game.current->u.field.step.value = 0; }

MATCH void Party_LeaderIdle(void) {
    const struct FieldRequests actions = {field_action, field_held, field_confused, field_reset_idle};
    if (!session_field_begin(g_Game.flags & GAME_FLAG_SCRIPT_ACTIVE, g_AreaWalkFlags & AREA_WALK_ENTRY_PENDING,
                             g_GameRequest == GAME_REQUEST_AREA_CHANGE, actions)) return;
    Game_GetInput();
    SELF(Actor)->option_flags = 0;
    SELF(Actor)->counter = (u8)session_turn_ticks();
    SELF(Actor)->param.value = 0;
    Actor_RequestRoute(SELF(Actor)->direction);
    SELF(Actor)->header.step = 1;
}
