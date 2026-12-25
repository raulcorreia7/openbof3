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

    void Invalidate() noexcept { published.active = false; }

    [[nodiscard]] bool NeedsRoll(u32 frame) const noexcept { return whelp_scene::NeedsRoll(sequence, phase, frame); }

    [[nodiscard]] bool NeedsMusic(u32 request) const noexcept {
        return whelp_scene::NeedsMusic(sequence, phase, request);
    }

    [[nodiscard]] Effects Advance(const Input& input, bool rolled) noexcept {
        whelp_scene::State state{.sequence = sequence, .phase = phase, .remaining = remaining, .strength = strength};
        Effects out{};
        if (state.sequence == Sequence::Escape) {
            out = whelp_scene::AdvanceEscape(state, input);
        } else if (state.sequence == Sequence::Capture) {
            out = whelp_scene::AdvanceCapture(state, input);
        } else if (state.sequence != Sequence::Awakening) {
            out = whelp_scene::AdvanceTrain(state, input);
        } else {
            out = whelp_scene::AdvanceAwakening(state, input, rolled);
        }
        phase = state.phase;
        remaining = state.remaining;
        strength = state.strength;
        return out;
    }
};

} // namespace bof3
