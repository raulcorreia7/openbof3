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
    namespace k = detail::ambush;
    switch (state.phase) {
    case 0:
        state.phase = 1;
        return {Cue::AmbushStart};
    case 1:
    case 2: {
        const bool rising = state.phase == 1;
        if (!rising && state.request != k::kLiftStartRequest) return {};
        if (input.next_tick < rules.pan_ticks)
            return {.kind = Cue::Lift, .offset = rising ? rules.lift : -rules.lift, .tick = input.next_tick};
        ++state.phase;
        return {.kind = Cue::Settle, .offset = rising ? rules.height : 0};
    }
    case k::kPhaseLiftSettled:
        return {state.request == k::kPromptRequest ? Cue::Prompt : Cue::None};
    case k::kPhaseLiftReady:
        if (state.request == k::kReadyRequest && !input.moving) {
            state.phase = 0;
            return {Cue::AmbushReady};
        }
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue AdvanceAmbushShots(State& state, const Rules& rules, Input input) noexcept {
    namespace k = detail::ambush;
    switch (state.phase) {
    case k::kPhaseShotTheme:
        if (state.request == k::kShotThemeRequest) {
            state.phase = k::kPhaseShotMiddle;
            return {Cue::Theme};
        }
        return {};
    case k::kPhaseShotMiddle:
        return state.request == k::kShotMiddleRequest ? Cue{.kind = Cue::Shot, .angle = rules.middle} : Cue{};
    case k::kPhaseShotClose:
        return state.request == k::kShotCloseRequest ? Cue{.kind = Cue::Shot, .angle = rules.close} : Cue{};
    case k::kPhaseShotLast:
        return state.request == k::kShotLastRequest ? Cue{.kind = Cue::LastShot, .angle = rules.middle} : Cue{};
    case k::kPhaseShotLock:
        if (!input.actor_busy) {
            state.phase = k::kPhaseShotEnd;
            state.request = k::kShotLockRequest;
            return {Cue::Lock};
        }
        return {};
    case k::kPhaseShotEnd:
        if (state.request == k::kShotEndRequest) {
            state = {.request = state.request};
            return {Cue::AmbushEnd};
        }
        return {};
    default:
        return {};
    }
}

[[nodiscard]] constexpr Cue AdvanceAmbushRoad(State& state, const Rules& rules, Input input) noexcept {
    namespace k = detail::ambush;
    if (state.phase >= k::kPhaseShotTheme) return AdvanceAmbushShots(state, rules, input);
    switch (state.phase) {
    case k::kPhaseRoadStart:
        state.phase = k::kPhaseRoadTrack;
        return {Cue::RoadParty};
    case k::kPhaseRoadTrack:
        if (state.request == 1) {
            state.phase = k::kPhaseRoadFirstMove;
            return {.kind = Cue::Track, .target = rules.outlook, .speed = rules.speed};
        }
        return {};
    case k::kPhaseRoadFirstMove:
    case k::kPhaseRoadSecondMove:
        if (!input.moving) {
            const bool first = state.phase == k::kPhaseRoadFirstMove;
            state.phase = first ? k::kPhaseRoadFirstShot : k::kPhaseShotTheme;
            state.request = first ? 2 : k::kRoadResumeRequest;
            return {Cue::Signal};
        }
        return {};
    case k::kPhaseRoadFirstShot:
        if (state.request == k::kRoadFirstShotRequest)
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
    namespace k = detail::ambush;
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
            state.phase = k::kPhasePlateEnter;
            return {Cue::Unlock};
        }
        return {};
    case k::kPhasePlateEnter:
        state.phase = k::kPhasePlateInside;
        return {Cue::EnterHut, rules.hut};
    case k::kPhasePlateInside:
        state.request = 2;
        state.phase = k::kPhasePlateAward;
        return {Cue::Inside};
    case k::kPhasePlateAward:
        if (state.request == k::kPlateAwardRequest) {
            state = {0, state.request, 1, 2};
            return {.kind = Cue::Award, .plates = rules.plates};
        }
        return {};
    default:
        return {};
    }
}

} // namespace bof3::cedar_scene
