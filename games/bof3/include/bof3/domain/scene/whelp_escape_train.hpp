#pragma once

#include <bof3/domain/scene/whelp_types.hpp>
#include <bof3/types.hpp>

namespace bof3::whelp_scene {

namespace detail::escape {
inline constexpr u32 kPhaseCaptureFocus = 3u;
inline constexpr u32 kPhaseCaptureWait = 4u;
inline constexpr u32 kPhaseCaptureHold = 5u;
inline constexpr u32 kPhaseCapturePan = 6u;
inline constexpr u32 kPhaseCaptureRestore = 7u;
inline constexpr u32 kPhaseCaptureDock = 8u;
inline constexpr u32 kCaptureWorkerRequest = 13u;
inline constexpr u32 kCaptureRestoreRequest = 36u;
inline constexpr u32 kCaptureDockRequest = 37u;
inline constexpr u32 kCaptureFocusTicks = 30u;
inline constexpr u32 kCaptureHoistTicks = 32u;

inline constexpr u32 kDockSyncSignal = 113u;
inline constexpr u32 kDockLeaveTicks = 60u;

inline constexpr u32 kRailcarWaitTicks = 50u;
inline constexpr u32 kRailcarApproachSignal = 3u;
inline constexpr u32 kRailcarReadyPhase = 3u;
inline constexpr u32 kRailcarReadySignal = 4u;
inline constexpr u32 kRailcarBoardSignal = 9u;
inline constexpr u32 kRailcarBoardTicks = 600u;

inline constexpr u32 kEscapePhaseLeave = 50u;
inline constexpr u32 kEscapePhaseEngineerDone = 13u;
inline constexpr u32 kEscapePhaseForemanDone = 23u;
inline constexpr u32 kEscapePhaseMinersDone = 33u;
inline constexpr u32 kEscapeEngineerStart = 10u;
inline constexpr u32 kEscapeEngineerRequest = 11u;
inline constexpr u32 kEscapeForemanStart = 20u;
inline constexpr u32 kEscapeForemanRequest = 5u;
inline constexpr u32 kEscapeMinersStart = 30u;
inline constexpr u32 kEscapeMinersRequest = 4u;
} // namespace detail::escape

[[nodiscard]] constexpr Effects AdvanceCaptureHoist(State& state, const Input& input) noexcept {
    using enum Action;
    namespace k = detail::escape;
    switch (state.phase) {
    case k::kPhaseCaptureHold:
        // Count only frames with no active window effect. Unlike the
        // following pan, this wait ends on the last decrement.
        if (input.idle && --state.remaining == 0) {
            state.remaining = k::kCaptureHoistTicks;
            ++state.phase;
            return {Hoist};
        }
        break;
    case k::kPhaseCapturePan:
        if (!TickRemaining(state.remaining)) return {Pan};
        ++state.phase;
        return {.request_delta = 1};
    case k::kPhaseCaptureRestore:
        if (input.request == k::kCaptureRestoreRequest) {
            ++state.phase;
            return {RestoreMusic};
        }
        break;
    case k::kPhaseCaptureDock:
        if (input.request == k::kCaptureDockRequest) {
            state.phase = 0;
            return {EnterDock};
        }
        break;
    default:
        break;
    }
    return {};
}

[[nodiscard]] constexpr Effects AdvanceCapture(State& state, const Input& input) noexcept {
    using enum Action;
    namespace k = detail::escape;
    if (state.phase >= k::kPhaseCaptureHold) return AdvanceCaptureHoist(state, input);
    switch (state.phase) {
    case 0:
        ++state.phase;
        return {OpenRoute};
    case 1:
        if (input.request == k::kCaptureWorkerRequest) {
            ++state.phase; // The battle supplies the continuation.
            return {WorkerAndOperator};
        }
        break;
    case k::kPhaseCaptureFocus:
        ++state.phase;
        return {CaptureMessage};
    case k::kPhaseCaptureWait:
        if (!input.blocked) {
            state.remaining = k::kCaptureFocusTicks;
            ++state.phase;
            return {FocusCage};
        }
        break;
    default:
        break;
    }
    return {};
}

[[nodiscard]] constexpr Effects AdvanceDock(State& state) noexcept {
    namespace k = detail::escape;
    // The area script reuses the quake byte for its synchronization signal.
    if (state.phase == 0 && state.strength == k::kDockSyncSignal) {
        state.remaining = k::kDockLeaveTicks;
        state.phase = 2;
    } else if (state.phase == 2 && TickRemaining(state.remaining)) {
        state.phase = 0;
        state.strength = 0;
        return {Action::LeaveDock};
    }
    return {};
}

[[nodiscard]] constexpr Effects AdvanceRailcar(State& state, const Input& input) noexcept {
    namespace k = detail::escape;
    const auto signal = state.strength;
    if (state.phase == 0 && input.idle) {
        state.remaining = k::kRailcarWaitTicks;
        ++state.phase;
    } else if (state.phase == 1) {
        // The final rattle consumes both random draws before changing area.
        const bool approach = signal == k::kRailcarApproachSignal && TickRemaining(state.remaining);
        if (approach) ++state.phase;
        return {.action = approach ? Action::Approach : Action::Wait, .rattle = (signal & 1u) != 0};
    } else if (state.phase == 2 && input.idle) {
        ++state.phase;
        state.strength = k::kRailcarReadySignal;
    } else if (state.phase == k::kRailcarReadyPhase && signal == k::kRailcarBoardSignal) {
        state.phase = 0;
        state.remaining = k::kRailcarBoardTicks;
        return {Action::Board};
    }
    return {};
}

[[nodiscard]] constexpr Effects AdvanceTrain(State& state, const Input& input) noexcept {
    if (state.sequence == Sequence::Breakout) return {state.phase == 0 ? Action::Breakout : Action::Wait};
    if (state.sequence == Sequence::Dock) return AdvanceDock(state);
    return AdvanceRailcar(state, input);
}

[[nodiscard]] constexpr Effects AdvanceEscape(State& state, const Input& input) noexcept {
    namespace k = detail::escape;
    if (state.phase == 0) {
        state.phase = input.room_step;
    } else if (state.phase == k::kEscapePhaseLeave) {
        state.phase = 0;
        return {Action::Leave};
    } else if (state.phase == k::kEscapePhaseEngineerDone || state.phase == k::kEscapePhaseForemanDone ||
               state.phase == k::kEscapePhaseMinersDone) {
        state.phase = 0;
        return {.action = Action::Resume, .request_delta = 1};
    } else {
        struct Room {
            u32 start, request;
            Action meet, battle;
        };
        constexpr Room kRooms[]{
            {k::kEscapeEngineerStart, k::kEscapeEngineerRequest, Action::MeetEngineer, Action::FightEngineer},
            {k::kEscapeForemanStart, k::kEscapeForemanRequest, Action::MeetForeman, Action::FightForeman},
            {k::kEscapeMinersStart, k::kEscapeMinersRequest, Action::MeetMiners, Action::FightMiners}};
        for (const auto& room : kRooms) {
            if (state.phase == room.start && (room.start == k::kEscapeEngineerStart || !input.blocked)) {
                ++state.phase;
                return {room.meet};
            }
            if (state.phase == room.start + 1 && input.request == room.request) {
                ++state.phase;
                return {room.battle};
            }
        }
    }
    return {};
}

} // namespace bof3::whelp_scene
