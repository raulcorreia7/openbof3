#pragma once

#include <bof3/domain/scene/cedar_types.hpp>
#include <bof3/types.hpp>

namespace bof3::cedar_scene {

namespace detail::wake {
inline constexpr i32 kArriveHomeRequest = 30;
inline constexpr u32 kWakeDreamRequest = 10u;
inline constexpr u32 kWakeRouteDream = 3u;
inline constexpr u32 kWakePhaseFlash = 3u;
inline constexpr u32 kWakePhaseFade = 4u;
inline constexpr u32 kWakePhaseWaitIdle = 8u;
inline constexpr u32 kWakePhaseMorning = 9u;
inline constexpr u32 kWakeMorningRequest = 3u;
inline constexpr u32 kWakeRouteMorning = 4u;
inline constexpr u32 kWakePhaseOutside = 10u;
inline constexpr u32 kWakeRouteOutside = 5u;
inline constexpr u32 kWakePhaseControl = 11u;
inline constexpr u32 kSignalRevisitFirst = 3u;
inline constexpr u32 kSignalRevisitSecond = 4u;
inline constexpr u32 kSignalBeam = 7u;
inline constexpr u32 kSignalReveal = 8u;
inline constexpr i32 kAmbushInputRequest = 41;
inline constexpr i32 kAmbushInputPhase = 4;
} // namespace detail::wake

[[nodiscard]] constexpr Cue AdvanceArrive(State& state, const Rules& rules) noexcept {
    if (state.phase == 0 && state.request == 1) {
        state = {1, state.request, 1, 1};
        return {Cue::Tree, rules.tree};
    }
    if (state.phase == 1) {
        state.phase = 2;
        return {Cue::Pan};
    }
    if (state.phase == 2 && state.request == detail::wake::kArriveHomeRequest) {
        state = {};
        return {Cue::Home, rules.cabin};
    }
    return {};
}

[[nodiscard]] constexpr Cue AdvanceWake(State& state, const Rules& rules, Input input) noexcept {
    // Room programs signal each camera cut through the request byte.
    struct Cut {
        u32 phase, request, route;
        Cue::Kind cue;
        Position target;
    };
    const Cut cuts[]{
        {0, 2, 1, Cue::Bedside, rules.bedside},
        {1, detail::wake::kWakeRouteMorning, 2, Cue::Doorway, rules.doorway},
        {2, detail::wake::kWakeDreamRequest, detail::wake::kWakeRouteDream, Cue::Dream, rules.dream},
        {detail::wake::kWakePhaseMorning, detail::wake::kWakeMorningRequest, detail::wake::kWakeRouteMorning,
         Cue::Morning, rules.morning},
        {detail::wake::kWakePhaseOutside, 1, detail::wake::kWakeRouteOutside, Cue::Outside, rules.doorway},
    };
    for (const auto& cut : cuts) {
        if (state.phase != cut.phase || state.request != cut.request) continue;
        state.route = cut.route;
        if (cut.cue == Cue::Dream) state.signal = detail::wake::kSignalBeam;
        if (cut.cue == Cue::Morning) state.signal = 0;
        ++state.phase;
        return {cut.cue, cut.target};
    }
    if (state.phase == detail::wake::kWakePhaseFlash && state.request == 1) {
        state.phase = detail::wake::kWakePhaseFade;
        return {Cue::Flash};
    }
    if (state.phase == detail::wake::kWakePhaseFade && input.idle) {
        state.phase = detail::wake::kWakePhaseWaitIdle;
        return {Cue::Fade};
    }
    if (state.phase == detail::wake::kWakePhaseWaitIdle && input.idle) {
        state.request = 2;
        state.phase = detail::wake::kWakePhaseMorning;
    } else if (state.phase == detail::wake::kWakePhaseControl && state.request == 1 && !input.moving) {
        state = {};
        return {Cue::Control};
    }
    return {};
}

[[nodiscard]] constexpr Cue AdvanceCabinEntry(const State& state, Input input) noexcept {
    switch (state.signal) {
    case 0:
        return {input.complete ? Cue::None : Cue::ShowCabin};
    case detail::wake::kSignalRevisitFirst:
    case detail::wake::kSignalRevisitSecond:
        return {Cue::Revisit};
    case detail::wake::kSignalBeam:
        return {input.complete ? Cue::None : Cue::Beam};
    case detail::wake::kSignalReveal:
        return {Cue::Reveal};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue AdvancePartyEntry(State& state, const Rules& rules, Input input) noexcept {
    switch (input.stage) {
    case Stage::OpeningParty:
        return {.kind = Cue::Assemble, .lineup = rules.opening};
    case Stage::FarmParty:
        return {.kind = Cue::Assemble, .lineup = rules.farm};
    case Stage::AmbushInput:
        if (!input.pressed) return {};
        state.request = detail::wake::kAmbushInputRequest;
        state.phase = detail::wake::kAmbushInputPhase;
        return {Cue::Signal};
    case Stage::AmbushSpawned:
        ++state.phase;
        return {Cue::None};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue AdvanceEntry(State& state, const Rules& rules, Input input) noexcept {
    switch (input.stage) {
    case Stage::EnterWoods:
        if (input.complete || state.signal) return {};
        state.phase = 0;
        return {Cue::Begin};
    case Stage::EnterCabin:
        return AdvanceCabinEntry(state, input);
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
        return AdvancePartyEntry(state, rules, input);
    }
}

} // namespace bof3::cedar_scene
