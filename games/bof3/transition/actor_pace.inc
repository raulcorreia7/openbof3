#include "session_pace.h"

// The timer belongs to the current script actor, but the pending move count
// belongs to the row passed to the wander handler.
static u8 actor_pace(unsigned kind, Actor* actor, u8 divisor, s32 flags) {
    if (kind >= ACTOR_PACE_COUNT) return 0;
    const unsigned cadence = kind < ACTOR_PACE_PARTY_STEP ? 0 : kind - ACTOR_PACE_PARTY_STEP + 1;
    const struct PaceBeat beat = session_pace_actor(cadence, flags & 1, flags & 2, cadence && actor->move_timer);
    if (beat.moves && actor->move_timer < 0xFAu) actor->move_timer += (u8)beat.moves;
    if (beat.start && divisor) {
        SELF(Actor)->timer = (u8)(0x20 / divisor);
        SELF(Actor)->counter = SELF(Actor)->timer >> 1;
    }
    return (u8)beat.ready;
}

MATCH u8 Actor_PaceFree(Actor* actor, u8 divisor, s32 flags) {
    return actor_pace(ACTOR_PACE_FREE, actor, divisor, flags);
}
