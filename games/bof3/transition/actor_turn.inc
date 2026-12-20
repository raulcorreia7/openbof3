#include "session_actor_turn.h"

static inline struct SessionActorTurnRamp actor_turn_read(s32 index) {
    struct SessionActorTurnRamp ramp;
    ramp.flags     = g_ActorTurnRamps[index].flags;
    ramp.frames_xy = g_ActorTurnRamps[index].frames_xy;
    ramp.frames_z  = g_ActorTurnRamps[index].frames_z;
    ramp.unk_03    = g_ActorTurnRamps[index].unk_03;
    ramp.dx        = g_ActorTurnRamps[index].delta.x;
    ramp.dy        = g_ActorTurnRamps[index].delta.y;
    ramp.dz        = g_ActorTurnRamps[index].delta.z;
    return ramp;
}

static inline void actor_turn_write(s32 index, struct SessionActorTurnRamp ramp) {
    g_ActorTurnRamps[index].frames_xy = ramp.frames_xy;
    g_ActorTurnRamps[index].frames_z  = ramp.frames_z;
    g_ActorTurnRamps[index].unk_03    = ramp.unk_03;
    g_ActorTurnRamps[index].flags     = ramp.flags;
    g_ActorTurnRamps[index].delta.x   = ramp.dx;
    g_ActorTurnRamps[index].delta.y   = ramp.dy;
    g_ActorTurnRamps[index].delta.z   = ramp.dz;
}

static inline void actor_turn_ramp_clear_impl(s32 index) {
    const s32 slot = index & BYTE_MASK;
    actor_turn_write(slot, session_actor_turn_clear(actor_turn_read(slot)));
}

static inline void actor_turn_ramp_step_impl(void) {
    Actor* work;
    s8 slot;
    struct SessionActorTurnStep result;
    if (!session_actor_turn_ramp_active(SELF(Actor)->vars[3])) return;
    slot = (s8)(g_CurrentActor - g_PartyActors);
    if (slot < 0) slot = 4;
    result = session_actor_turn_step(actor_turn_read(slot));
    actor_turn_write(slot, result.ramp);
    work = SELF(Actor);
    if (result.step_xy) {
        work->angle.x += result.ramp.dx;
        work->angle.y += result.ramp.dy;
    }
    if (result.step_z) work->angle.z += result.ramp.dz;
}

static inline u8 actor_turn_random_impl(Actor* record) {
    unsigned                   direction;
    s32                        roll;
    struct SessionActorTurnRandom result;

    direction = SELF(Actor)->direction;
    roll      = FAKE_CALL_EXTRA_ARG(rand, s32, s32, 0x80);
    result    = session_actor_turn_random(direction, (unsigned)roll);
    if (result.changed) {
        SELF(Actor)->direction = (u8)result.direction;
        record->interaction_flags |= 8;
    }
    return SELF(Actor)->direction;
}
