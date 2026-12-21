#pragma once

#include <bof3/story_bindings.hpp>
#include <bof3/types.hpp>

#include "session_cage.h"

namespace bof3::transition {

inline CageUpdate dispatch_cage(const StoryBindings& controls, CageInput input) {
    auto& scene = *controls.cage;
    const auto& state = input.state;
    // The scenario pre-decrements a 16-bit timer and stores streaks in bytes.
    const bool pre_decrement =
        state.phase == CageEscape::Enter || state.phase == CageEscape::Prompt || state.phase == CageEscape::Rock;
    const u32 timer = pre_decrement && !state.timer ? 1u << 16 : state.timer;
    scene.state = {state.phase, timer, state.taps, state.idle, state.signal};
    const auto increment = [](u32 value) noexcept { return (value + 1u) & 0xffu; };
    const auto cue =
        controls.advance_cage(scene, {input.frame, input.facing, input.window_idle != 0, input.up != 0,
                                      input.right != 0, input.down != 0, input.left != 0, input.direction, increment});
    const auto to_script = [](CageEscape::State value) {
        return CageState{value.phase, value.timer, value.taps, value.idle, value.signal};
    };
    using Kind = CageEscape::Cue;
    auto after = to_script(scene.state);
    // A winning press clears the timer before the script's final decrement.
    if (cue.won) after.timer = 0xffffu;
    return {after,
            to_script(cue.during),
            cue.x,
            cue.y,
            cue.direction,
            cue.clear_before,
            cue.clear_after,
            cue.kind == Kind::Start,
            cue.kind == Kind::Tilt,
            cue.kind == Kind::Rattle,
            cue.kind == Kind::FadeOut,
            cue.kind == Kind::Woods};
}

} // namespace bof3::transition
