#include <bof3/field_controls.hpp>

#include "session_actor_turn.h"
#include "session_field.h"

#include <cstdint>

int session_actor_turn_ramp_active(unsigned mode) {
    return session_field_controls().turning.ramp_active(mode) ? 1 : 0;
}

void session_actor_turn_clear(unsigned slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) *ramp = session_field_controls().turning.clear(*ramp);
}

SessionTurnDelta session_actor_turn_step(unsigned slot) {
    const auto delta = session_turn_ramps().advance(slot, session_field_controls().turning);
    return {delta.x, delta.y, delta.z};
}

SessionActorTurnRandom session_actor_turn_random(unsigned direction, unsigned roll) {
    const auto result = session_field_controls().turning.random(direction, roll);
    return {result.direction, result.changed ? 1 : 0};
}

void session_actor_turn_start(unsigned slot, int frames_xy, int frames_z, int x, int y, int z) {
    session_turn_ramps().start(slot, frames_xy, frames_z, {x, y, z});
}

int session_actor_turn_moving(unsigned slot) {
    return session_turn_ramps().moving(slot) ? 1 : 0;
}

int session_actor_turn_locked(unsigned slot) {
    const auto* ramp = session_turn_ramps().find(slot);
    return ramp && (ramp->flags & 1u) != 0 ? 1 : 0;
}

void session_actor_turn_toggle(unsigned slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) ramp->flags ^= 1u;
}

void session_actor_turn_lock(unsigned slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) ramp->flags |= 1u;
}

void session_actor_turn_stop(unsigned slot) {
    if (auto* ramp = session_turn_ramps().find(slot)) ramp->delta = {};
}

void session_actor_turn_pitch(unsigned slot, int frames, int delta) {
    if (auto* ramp = session_turn_ramps().find(slot)) {
        ramp->frames_xy = static_cast<std::int8_t>(frames);
        ramp->delta.x = delta;
    }
}

void session_actor_turn_mirror(unsigned slot, int frames, int angle) {
    if (auto* ramp = session_turn_ramps().find(slot); ramp && frames > 0) {
        ramp->frames_xy = 0;
        ramp->frames_z = static_cast<std::int8_t>(frames);
        ramp->delta.z = angle / frames;
    }
}
