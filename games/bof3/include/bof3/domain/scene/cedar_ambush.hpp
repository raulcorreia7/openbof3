#pragma once

#include <bof3/domain/scene/cedar_types.hpp>
#include <bof3/types.hpp>

namespace bof3::cedar_scene {

[[nodiscard]] constexpr Cue advance_ambush_lift(State& state, const Rules& rules, Input input) noexcept {
    switch (state.phase) {
    case 0:
        state.phase = 1;
        return {Cue::AmbushStart};
    case 1:
    case 2: {
        const bool rising = state.phase == 1;
        if (!rising && state.request != 31) return {};
        if (input.next_tick < rules.pan_ticks)
            return {.kind = Cue::Lift, .offset = rising ? rules.lift : -rules.lift, .tick = input.next_tick};
        ++state.phase;
        return {.kind = Cue::Settle, .offset = rising ? rules.height : 0};
    }
    case 3:
        return {state.request == 40 ? Cue::Prompt : Cue::None};
    case 4:
        if (state.request == 42 && !input.moving) {
            state.phase = 0;
            return {Cue::AmbushReady};
        }
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue advance_ambush_shots(State& state, const Rules& rules, Input input) noexcept {
    switch (state.phase) {
    case 17:
        if (state.request == 10) {
            state.phase = 18;
            return {Cue::Theme};
        }
        return {};
    case 18:
        return state.request == 11 ? Cue{.kind = Cue::Shot, .angle = rules.middle} : Cue{};
    case 19:
        return state.request == 16 ? Cue{.kind = Cue::Shot, .angle = rules.close} : Cue{};
    case 20:
        return state.request == 24 ? Cue{.kind = Cue::LastShot, .angle = rules.middle} : Cue{};
    case 21:
        if (!input.actor_busy) {
            state.phase = 22;
            state.request = 25;
            return {Cue::Lock};
        }
        return {};
    case 22:
        if (state.request == 34) {
            state = {.request = state.request};
            return {Cue::AmbushEnd};
        }
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue advance_ambush_road(State& state, const Rules& rules, Input input) noexcept {
    if (state.phase >= 17) return advance_ambush_shots(state, rules, input);
    switch (state.phase) {
    case 10:
        state.phase = 11;
        return {Cue::RoadParty};
    case 11:
        if (state.request == 1) {
            state.phase = 12;
            return {.kind = Cue::Track, .target = rules.outlook, .speed = rules.speed};
        }
        return {};
    case 12:
    case 14:
        if (!input.moving) {
            const bool first = state.phase == 12;
            state.phase = first ? 13 : 17;
            state.request = first ? 2 : 4;
            return {Cue::Signal};
        }
        return {};
    case 13:
        if (state.request == 3)
            return {.kind = Cue::FirstShot, .target = rules.road, .speed = rules.speed, .angle = rules.first};
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue advance_ambush(State& state, const Rules& rules, Input input) noexcept {
    if (state.phase <= 4) return advance_ambush_lift(state, rules, input);
    return advance_ambush_road(state, rules, input);
}

[[nodiscard]] constexpr Cue advance_plate(State& state, const Rules& rules, Input input) noexcept {
    switch (state.phase) {
    case 0:
        state.phase = input.rei_leads ? 2 : 1;
        return {input.rei_leads ? Cue::PickLock : Cue::Locked};
    case 1:
        if (!input.message) {
            state = {};
            return {Cue::Return};
        }
        return {};
    case 2:
        if (!input.message) {
            state.phase = 10;
            return {Cue::Unlock};
        }
        return {};
    case 10:
        state.phase = 11;
        return {Cue::EnterHut, rules.hut};
    case 11:
        state.request = 2;
        state.phase = 12;
        return {Cue::Inside};
    case 12:
        if (state.request == 22) {
            state = {0, state.request, 1, 2};
            return {.kind = Cue::Award, .plates = rules.plates};
        }
        return {};
    default:
        return {};
    }
}

} // namespace bof3::cedar_scene
