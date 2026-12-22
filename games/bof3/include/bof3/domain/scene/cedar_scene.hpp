#pragma once

#include <bof3/domain/scene/cedar_ambush.hpp>
#include <bof3/domain/scene/cedar_arrival_wake.hpp>
#include <bof3/domain/scene/cedar_types.hpp>
#include <bof3/types.hpp>

namespace bof3 {

// Area programs also write these values on arrival, after saves and while a
// scene is waiting. The caller supplies the currently visible script state.
struct CedarScene {
    using Stage = cedar_scene::Stage;
    using State = cedar_scene::State;
    using Position = cedar_scene::Position;
    using Lineup = cedar_scene::Lineup;
    using Angle = cedar_scene::Angle;
    using Rules = cedar_scene::Rules;
    using Input = cedar_scene::Input;
    using Cue = cedar_scene::Cue;

    State state{};
    Rules rules{};

    [[nodiscard]] Cue advance(Input input) noexcept {
        switch (input.stage) {
        case Stage::Plate:
            return cedar_scene::advance_plate(state, rules, input);
        case Stage::Ambush:
            return cedar_scene::advance_ambush(state, rules, input);
        case Stage::Arrival:
            return cedar_scene::advance_arrive(state, rules);
        case Stage::Waking:
            return cedar_scene::advance_wake(state, rules, input);
        default:
            return cedar_scene::advance_entry(state, rules, input);
        }
    }
};

} // namespace bof3
