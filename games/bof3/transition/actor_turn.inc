#include "session_actor_turn.h"

unsigned session_actor_turn_slots(void) { return ACTOR_TURN_RAMP_COUNT; }

MATCH void Actor_TurnRampClear(s32 index) { session_actor_turn_clear(index & BYTE_MASK); }

MATCH void Actor_TurnRampStep(void* unused) {
    Actor* work;
    s8 slot;
    struct SessionTurnDelta delta;
    if (!session_actor_turn_ramp_active(SELF(Actor)->vars[3])) return;
    slot = (s8)(g_CurrentActor - g_PartyActors);
    if (slot < 0) slot = ACTOR_TURN_RAMP_COUNT - 1;
    delta = session_actor_turn_step(slot);
    work = SELF(Actor);
    work->angle.x += delta.x;
    work->angle.y += delta.y;
    work->angle.z += delta.z;
}

MATCH u8 Actor_TurnRandom(Actor* record) {
    unsigned direction;
    s32 roll;
    struct SessionActorTurnRandom result;

    direction = SELF(Actor)->direction;
    roll = FAKE_CALL_EXTRA_ARG(rand, s32, s32, 0x80);
    result = session_actor_turn_random(direction, (unsigned)roll);
    if (result.changed) {
        SELF(Actor)->direction = (u8)result.direction;
        record->interaction_flags |= 8;
    }
    return SELF(Actor)->direction;
}
