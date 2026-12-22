#pragma once

#include <bof3/domain/scene/whelp_awakening.hpp>
#include <bof3/domain/scene/whelp_escape_train.hpp>
#include <bof3/domain/scene/whelp_types.hpp>
#include <bof3/types.hpp>

namespace bof3 {

// One dispatch from the whelp's awakening through boarding the train. Timers count scenario
// dispatches, including those in which field movement is suspended.
struct WhelpScene {
    using Sequence = whelp_scene::Sequence;
    using Awakening = whelp_scene::Awakening;
    using enum Awakening;
    using Action = whelp_scene::Action;
    using Input = whelp_scene::Input;
    using Effects = whelp_scene::Effects;
    using Published = whelp_scene::Published;

    Sequence sequence{};
    u32 phase{}, remaining{};
    // This is the script's shared byte, which can also be changed by area programs.
    u8 strength{};
    Published published{};

    void invalidate() noexcept { published.active = false; }

    [[nodiscard]] bool needs_roll(u32 frame) const noexcept { return whelp_scene::needs_roll(sequence, phase, frame); }

    [[nodiscard]] bool needs_music(u32 request) const noexcept {
        return whelp_scene::needs_music(sequence, phase, request);
    }

    [[nodiscard]] Effects advance(const Input& input, bool rolled) noexcept {
        whelp_scene::State state{.sequence = sequence, .phase = phase, .remaining = remaining, .strength = strength};
        Effects out{};
        if (state.sequence == Sequence::Escape) {
            out = whelp_scene::advance_escape(state, input);
        } else if (state.sequence == Sequence::Capture) {
            out = whelp_scene::advance_capture(state, input);
        } else if (state.sequence != Sequence::Awakening) {
            out = whelp_scene::advance_train(state, input);
        } else {
            out = whelp_scene::advance_awakening(state, input, rolled);
        }
        phase = state.phase;
        remaining = state.remaining;
        strength = state.strength;
        return out;
    }
};

} // namespace bof3
