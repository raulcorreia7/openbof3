#pragma once

#include <bof3/domain/scene/cedar_types.hpp>
#include <bof3/types.hpp>

namespace bof3::cedar_scene {

namespace detail::ambush {
inline constexpr i32 kLiftStartRequest = 31;
inline constexpr i32 kPromptRequest = 40;
inline constexpr i32 kReadyRequest = 42;
inline constexpr i32 kPhaseLiftSettled = 3;
inline constexpr i32 kPhaseLiftReady = 4;

inline constexpr i32 kPhaseRoadStart = 10;
inline constexpr i32 kPhaseRoadTrack = 11;
inline constexpr i32 kPhaseRoadFirstMove = 12;
inline constexpr i32 kPhaseRoadFirstShot = 13;
inline constexpr i32 kPhaseRoadSecondMove = 14;
inline constexpr i32 kRoadFirstShotRequest = 3;
inline constexpr i32 kRoadResumeRequest = 4;

inline constexpr i32 kPhaseShotTheme = 17;
inline constexpr i32 kPhaseShotMiddle = 18;
inline constexpr i32 kPhaseShotClose = 19;
inline constexpr i32 kPhaseShotLast = 20;
inline constexpr i32 kPhaseShotLock = 21;
inline constexpr i32 kPhaseShotEnd = 22;
inline constexpr i32 kShotThemeRequest = 10;
inline constexpr i32 kShotMiddleRequest = 11;
inline constexpr i32 kShotCloseRequest = 16;
inline constexpr i32 kShotLastRequest = 24;
inline constexpr i32 kShotLockRequest = 25;
inline constexpr i32 kShotEndRequest = 34;

inline constexpr i32 kPhasePlateEnter = 10;
inline constexpr i32 kPhasePlateInside = 11;
inline constexpr i32 kPhasePlateAward = 12;
inline constexpr i32 kPlateAwardRequest = 22;
} // namespace detail::ambush

[[nodiscard]] constexpr Cue AdvanceAmbushLift(State& state, const Rules& rules, Input input) noexcept {
    switch (state.phase) {
    case 0:
        state.phase = 1;
        return {Cue::AmbushStart};
    case 1:
    case 2: {
        const bool rising = state.phase == 1;
        if (!rising && state.request != detail::ambush::kLiftStartRequest) return {};
        if (input.next_tick < rules.pan_ticks)
            return {.kind = Cue::Lift, .offset = rising ? rules.lift : -rules.lift, .tick = input.next_tick};
        ++state.phase;
        return {.kind = Cue::Settle, .offset = rising ? rules.height : 0};
    }
    case detail::ambush::kPhaseLiftSettled:
        return {state.request == detail::ambush::kPromptRequest ? Cue::Prompt : Cue::None};
    case detail::ambush::kPhaseLiftReady:
        if (state.request == detail::ambush::kReadyRequest && !input.moving) {
            state.phase = 0;
            return {Cue::AmbushReady};
        }
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue AdvanceAmbushShots(State& state, const Rules& rules, Input input) noexcept {
    switch (state.phase) {
    case detail::ambush::kPhaseShotTheme:
        if (state.request == detail::ambush::kShotThemeRequest) {
            state.phase = detail::ambush::kPhaseShotMiddle;
            return {Cue::Theme};
        }
        return {};
    case detail::ambush::kPhaseShotMiddle:
        return state.request == detail::ambush::kShotMiddleRequest ? Cue{.kind = Cue::Shot, .angle = rules.middle}
                                                                   : Cue{};
    case detail::ambush::kPhaseShotClose:
        return state.request == detail::ambush::kShotCloseRequest ? Cue{.kind = Cue::Shot, .angle = rules.close}
                                                                  : Cue{};
    case detail::ambush::kPhaseShotLast:
        return state.request == detail::ambush::kShotLastRequest ? Cue{.kind = Cue::LastShot, .angle = rules.middle}
                                                                 : Cue{};
    case detail::ambush::kPhaseShotLock:
        if (!input.actor_busy) {
            state.phase = detail::ambush::kPhaseShotEnd;
            state.request = detail::ambush::kShotLockRequest;
            return {Cue::Lock};
        }
        return {};
    case detail::ambush::kPhaseShotEnd:
        if (state.request == detail::ambush::kShotEndRequest) {
            state = {.request = state.request};
            return {Cue::AmbushEnd};
        }
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue AdvanceAmbushRoad(State& state, const Rules& rules, Input input) noexcept {
    if (state.phase >= detail::ambush::kPhaseShotTheme) return AdvanceAmbushShots(state, rules, input);
    switch (state.phase) {
    case detail::ambush::kPhaseRoadStart:
        state.phase = detail::ambush::kPhaseRoadTrack;
        return {Cue::RoadParty};
    case detail::ambush::kPhaseRoadTrack:
        if (state.request == 1) {
            state.phase = detail::ambush::kPhaseRoadFirstMove;
            return {.kind = Cue::Track, .target = rules.outlook, .speed = rules.speed};
        }
        return {};
    case detail::ambush::kPhaseRoadFirstMove:
    case detail::ambush::kPhaseRoadSecondMove:
        if (!input.moving) {
            const bool first = state.phase == detail::ambush::kPhaseRoadFirstMove;
            state.phase = first ? detail::ambush::kPhaseRoadFirstShot : detail::ambush::kPhaseShotTheme;
            state.request = first ? 2 : detail::ambush::kRoadResumeRequest;
            return {Cue::Signal};
        }
        return {};
    case detail::ambush::kPhaseRoadFirstShot:
        if (state.request == detail::ambush::kRoadFirstShotRequest)
            return {.kind = Cue::FirstShot, .target = rules.road, .speed = rules.speed, .angle = rules.first};
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue AdvanceAmbush(State& state, const Rules& rules, Input input) noexcept {
    if (state.phase <= detail::ambush::kPhaseLiftReady) return AdvanceAmbushLift(state, rules, input);
    return AdvanceAmbushRoad(state, rules, input);
}

[[nodiscard]] constexpr Cue AdvancePlate(State& state, const Rules& rules, Input input) noexcept {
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
            state.phase = detail::ambush::kPhasePlateEnter;
            return {Cue::Unlock};
        }
        return {};
    case detail::ambush::kPhasePlateEnter:
        state.phase = detail::ambush::kPhasePlateInside;
        return {Cue::EnterHut, rules.hut};
    case detail::ambush::kPhasePlateInside:
        state.request = 2;
        state.phase = detail::ambush::kPhasePlateAward;
        return {Cue::Inside};
    case detail::ambush::kPhasePlateAward:
        if (state.request == detail::ambush::kPlateAwardRequest) {
            state = {0, state.request, 1, 2};
            return {.kind = Cue::Award, .plates = rules.plates};
        }
        return {};
    default:
        return {};
    }
}

} // namespace bof3::cedar_scene
