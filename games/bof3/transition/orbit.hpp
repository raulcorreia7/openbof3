#pragma once

#include <bof3/field_bindings.hpp>
#include <bof3/types.hpp>

#include "session_orbit.h"

namespace bof3::transition {

inline OrbitUpdate dispatch_orbit(const FieldBindings& controls, const OrbitInput& input) {
    auto& orbit = *controls.orbit;
    const f64 turn = input.turn;
    // Scripts, map loads and camera pans can replace the pose between dispatches.
    orbit = {input.pitch / turn, input.yaw / turn, input.from_left != 0};
    const CameraOrbit::Range range{input.rest_pitch / turn, input.upper_pitch / turn, input.lower_yaw / turn,
                                   input.rest_yaw / turn,   input.upper_yaw / turn,   input.step / turn};
    const CameraOrbit::Input buttons{input.easing != 0, input.view != 0,  input.down != 0,
                                     input.up != 0,     input.right != 0, input.left != 0};
    const auto effect = controls.advance_orbit(orbit, range, buttons);
    return {static_cast<i32>(orbit.pitch * turn),
            static_cast<i32>(orbit.yaw * turn),
            effect.released && input.yaw != input.rest_yaw ? static_cast<i32>(orbit.from_left) : input.from_left,
            effect.released,
            effect.reset_pitch,
            effect.reset_yaw};
}

} // namespace bof3::transition
