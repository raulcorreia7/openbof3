#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "session_actor_turn.h"
#include "session_field.h"

using bof3::i8;

bof3::i32 session_actor_turn_ramp_active(bof3::u32 mode) {
    return session_field_controls().turning.ramp_active(mode) ? 1 : 0;
}

void session_actor_turn_clear(bof3::u32 slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) *ramp = session_field_controls().turning.clear(*ramp);
}

SessionTurnDelta session_actor_turn_step(bof3::u32 slot) {
    const auto delta = session_turn_ramps().advance(slot, session_field_controls().turning);
    return {delta.x, delta.y, delta.z};
}

SessionActorTurnRandom session_actor_turn_random(bof3::u32 direction, bof3::u32 roll) {
    const auto result = session_field_controls().turning.random(direction, roll);
    return {result.direction, result.changed ? 1 : 0};
}

void session_actor_turn_start(bof3::u32 slot, bof3::i32 frames_xy, bof3::i32 frames_z, bof3::i32 x, bof3::i32 y,
                              bof3::i32 z) {
    session_turn_ramps().start(slot, frames_xy, frames_z, {x, y, z});
}

bof3::i32 session_actor_turn_moving(bof3::u32 slot) {
    return session_turn_ramps().moving(slot) ? 1 : 0;
}

bof3::i32 session_actor_turn_locked(bof3::u32 slot) {
    const auto* ramp = session_turn_ramps().find(slot);
    return ramp && (ramp->flags & 1u) != 0 ? 1 : 0;
}

void session_actor_turn_toggle(bof3::u32 slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) ramp->flags ^= 1u;
}

void session_actor_turn_lock(bof3::u32 slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) ramp->flags |= 1u;
}

void session_actor_turn_stop(bof3::u32 slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) ramp->delta = {};
}

void session_actor_turn_pitch(bof3::u32 slot, bof3::i32 frames, bof3::i32 delta) {
    if (auto* ramp = session_turn_ramps().find(slot)) {
        ramp->frames_xy = static_cast<i8>(frames);
        ramp->delta.x = delta;
    }
}

void session_actor_turn_mirror(bof3::u32 slot, bof3::i32 frames, bof3::i32 angle) {
    if (auto* ramp = session_turn_ramps().find(slot); ramp && frames > 0) {
        ramp->frames_xy = 0;
        ramp->frames_z = static_cast<i8>(frames);
        ramp->delta.z = angle / frames;
    }
}
