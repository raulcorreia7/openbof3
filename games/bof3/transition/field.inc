#include "session_field.h"

// Direction bits are contiguous in the supplied pad. Keep that layout local.
#define FIELD_DIRECTIONS(keys) (((keys) & INPUT_DIRECTIONAL) / PADLup)

MATCH void Party_ReadFieldInput(void) {
    const unsigned held = g_PadStates[0].held;
    const unsigned count = (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) ? g_Game.party_size : 1;
    unsigned i;
    for (i = 0; i < count; ++i) {
        if (g_SaveData.characters[g_Game.members[i].character_index].status & STATUS_CONFUSED) break;
    }
    // Confusion keeps only action buttons. Otherwise preserve even unused pad bits.
    g_Game.input = (held & (i < count ? INPUT_ACTION_BUTTONS : ~INPUT_DIRECTIONAL)) |
                   (session_field_directions(FIELD_DIRECTIONS(held), i < count) * PADLup);
}

MATCH bool Game_GetInput(void) {
    const int facing = session_field_facing(FIELD_DIRECTIONS(g_Game.input));
    if (facing < 0) return 0;
    SELF(Actor)->direction = (u8)facing;
    return 1;
}

enum { FIELD_WALK_RATE = 3, FIELD_RUN_RATE = 4 };

MATCH static void Party_UpdateWalkSpeed(void) {
    const unsigned count = Party_CountOrder(PARTY_ORDER_FIELD);
    unsigned i;
    int pace;
    for (i = 0; i < count; ++i) {
        const u8 slot = g_CharSlot[g_SaveData.party.order[PARTY_ORDER_FIELD][i]];
        if (g_SaveData.characters[slot].status & STATUS_POISONED) break;
    }
    pace = session_field_pace(i < count, g_Game.flags & 0x200, g_Game.walk_flags & 0x20,
                              g_Game.input & g_InputMasks[FIELD_INPUT_RUN], g_SaveData.auto_run);
    if (pace >= 0) g_Game.current->u.field.counter.value = pace ? FIELD_RUN_RATE : FIELD_WALK_RATE;
}

static void field_move_actor(int animate) {
    Actor_Move();
    if (animate) Script_AnimStepLoop();
}

MATCH void Actor_MovementUpdate(void) {
    // Shared by followers, scripted actors and the first, already debited leader step.
    const int running = g_Game.current->u.field.counter.unsigned_value >= FIELD_RUN_RATE;
    field_move_actor(session_field_stride(1, running).animate);
}

MATCH void Party_LeaderMoveTimer(void) {
    struct FieldStride step;
    g_Game.current->u.field.mode.unsigned_value = 1;
    step = session_field_stride(SELF(Actor)->timer, g_Game.current->u.field.counter.unsigned_value >= FIELD_RUN_RATE);
    if (step.end) {
        Actor_EndFieldStep();
    } else {
        SELF(Actor)->timer = (u8)step.remaining;
        field_move_actor(step.animate);
    }
}

MATCH bool Area_CanStepBetween(s16 x0, s16 y0, s16 x1, s16 y1) {
    return session_field_path(x0, y0, x1, y1, Area_GetWidth, 1) != 0;
}

MATCH s32 Area_CanWalkBetween(s16 x0, s16 y0, s16 x1, s16 y1) {
    return session_field_path(x0, y0, x1, y1, Area_GetWidth, 0);
}
