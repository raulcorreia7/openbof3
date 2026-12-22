#pragma once

#include <bof3/field_motion.hpp>
#include <bof3/types.hpp>

#include "session_actor.h"
#include "session_field.h"

#include <cmath>

namespace bof3::transition::field_bridge {

// A binary64 value represents every imported coordinate and a full step exactly.
// Wrap only at the projection boundary, retaining the fractional height bits.
inline constexpr f64 kScale = 65536.0;

[[nodiscard]] inline i32 project_coordinate(f64 value, i32 fallback) {
    if (!std::isfinite(value)) return fallback;
    constexpr f64 half = kScale / 2;
    if (value >= -half && value < half) return static_cast<i32>(value * kScale);
    f64 wrapped = std::fmod(value, kScale);
    if (wrapped >= half) wrapped -= kScale;
    if (wrapped < -half) wrapped += kScale;
    return static_cast<i32>(wrapped * kScale);
}

[[nodiscard]] inline FieldMotion observe_motion(const FieldMotionFrame& frame) {
    return {frame.dx / kScale, frame.dy / kScale, static_cast<f64>(frame.dz), frame.remaining, true};
}

[[nodiscard]] inline FieldActor observe_actor(const FieldPhase& phase, u32 character, bool follower) {
    return {character,        phase.mode,       phase.step,       follower,
            phase.x / kScale, phase.y / kScale, phase.z / kScale, phase.facing};
}

} // namespace bof3::transition::field_bridge
