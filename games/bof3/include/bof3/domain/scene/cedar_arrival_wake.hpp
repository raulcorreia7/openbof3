#pragma once

#include <bof3/domain/scene/cedar_types.hpp>
#include <bof3/types.hpp>

namespace bof3::cedar_scene {

[[nodiscard]] constexpr Cue advance_arrive(State& state, const Rules& rules) noexcept {
    if (state.phase == 0 && state.request == 1) {
        state = {1, state.request, 1, 1};
        return {Cue::Tree, rules.tree};
    }
    if (state.phase == 1) {
        state.phase = 2;
        return {Cue::Pan};
    }
    if (state.phase == 2 && state.request == 30) {
        state = {};
        return {Cue::Home, rules.cabin};
    }
    return {};
}

[[nodiscard]] constexpr Cue advance_wake(State& state, const Rules& rules, Input input) noexcept {
    // Room programs signal each camera cut through the request byte.
    struct Cut {
        u32 phase, request, route;
        Cue::Kind cue;
        Position target;
    };
    const Cut cuts[]{
        {0, 2, 1, Cue::Bedside, rules.bedside},  {1, 4, 2, Cue::Doorway, rules.doorway},
        {2, 10, 3, Cue::Dream, rules.dream},     {9, 3, 4, Cue::Morning, rules.morning},
        {10, 1, 5, Cue::Outside, rules.doorway},
    };
    for (const auto& cut : cuts) {
        if (state.phase != cut.phase || state.request != cut.request) continue;
        state.route = cut.route;
        if (cut.cue == Cue::Dream) state.signal = 7;
        if (cut.cue == Cue::Morning) state.signal = 0;
        ++state.phase;
        return {cut.cue, cut.target};
    }
    if (state.phase == 3 && state.request == 1) {
        state.phase = 4;
        return {Cue::Flash};
    }
    if (state.phase == 4 && input.idle) {
        state.phase = 8;
        return {Cue::Fade};
    }
    if (state.phase == 8 && input.idle) {
        state.request = 2;
        state.phase = 9;
    } else if (state.phase == 11 && state.request == 1 && !input.moving) {
        state = {};
        return {Cue::Control};
    }
    return {};
}

[[nodiscard]] constexpr Cue advance_cabin_entry(const State& state, Input input) noexcept {
    switch (state.signal) {
    case 0:
        return {input.complete ? Cue::None : Cue::ShowCabin};
    case 3:
    case 4:
        return {Cue::Revisit};
    case 7:
        return {input.complete ? Cue::None : Cue::Beam};
    case 8:
        return {Cue::Reveal};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue advance_party_entry(State& state, const Rules& rules, Input input) noexcept {
    switch (input.stage) {
    case Stage::OpeningParty:
        return {.kind = Cue::Assemble, .lineup = rules.opening};
    case Stage::FarmParty:
        return {.kind = Cue::Assemble, .lineup = rules.farm};
    case Stage::AmbushInput:
        if (!input.pressed) return {};
        state.request = 41;
        state.phase = 4;
        return {Cue::Signal};
    case Stage::AmbushSpawned:
        ++state.phase;
        return {Cue::None};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue advance_entry(State& state, const Rules& rules, Input input) noexcept {
    switch (input.stage) {
    case Stage::EnterWoods:
        if (input.complete || state.signal) return {};
        state.phase = 0;
        return {Cue::Begin};
    case Stage::EnterCabin:
        return advance_cabin_entry(state, input);
    case Stage::EnterMap:
        state = {};
        return {Cue::WorldMap};
    case Stage::EnterMcNeil:
        if (input.complete) return {};
        state.request = state.phase = 0;
        return {Cue::Visit};
    case Stage::EnterFarm:
        if (state.signal != 0) return {};
        if (!input.invited) {
            state = {};
            return {Cue::ClearFarm};
        }
        if (input.complete) return {};
        // The camera descent continues at the previous sub-step.
        state.request = state.route = 0;
        return {Cue::Recruit};
    default:
        return advance_party_entry(state, rules, input);
    }
}

} // namespace bof3::cedar_scene
