#pragma once

#include <bof3/domain/scene/whelp_types.hpp>
#include <bof3/types.hpp>

namespace bof3::whelp_scene {

[[nodiscard]] constexpr Effects advance_capture_hoist(State& state, const Input& input) noexcept {
    using enum Action;
    switch (state.phase) {
    case 5:
        // Count only frames with no active window effect. Unlike the
        // following pan, this wait ends on the last decrement.
        if (input.idle && --state.remaining == 0) {
            state.remaining = 32;
            ++state.phase;
            return {Hoist};
        }
        break;
    case 6:
        if (!tick_remaining(state.remaining)) return {Pan};
        ++state.phase;
        return {.request_delta = 1};
    case 7:
        if (input.request == 36) {
            ++state.phase;
            return {RestoreMusic};
        }
        break;
    case 8:
        if (input.request == 37) {
            state.phase = 0;
            return {EnterDock};
        }
        break;
    default:
        break;
    }
    return {};
}

[[nodiscard]] constexpr Effects advance_capture(State& state, const Input& input) noexcept {
    using enum Action;
    if (state.phase >= 5) return advance_capture_hoist(state, input);
    switch (state.phase) {
    case 0:
        ++state.phase;
        return {OpenRoute};
    case 1:
        if (input.request == 13) {
            ++state.phase; // The battle supplies the continuation.
            return {WorkerAndOperator};
        }
        break;
    case 3:
        ++state.phase;
        return {CaptureMessage};
    case 4:
        if (!input.blocked) {
            state.remaining = 30;
            ++state.phase;
            return {FocusCage};
        }
        break;
    default:
        break;
    }
    return {};
}

[[nodiscard]] constexpr Effects advance_dock(State& state) noexcept {
    // The area script reuses the quake byte for its synchronization signal.
    if (state.phase == 0 && state.strength == 113) {
        state.remaining = 60;
        state.phase = 2;
    } else if (state.phase == 2 && tick_remaining(state.remaining)) {
        state.phase = 0;
        state.strength = 0;
        return {Action::LeaveDock};
    }
    return {};
}

[[nodiscard]] constexpr Effects advance_railcar(State& state, const Input& input) noexcept {
    const auto signal = state.strength;
    if (state.phase == 0 && input.idle) {
        state.remaining = 50;
        ++state.phase;
    } else if (state.phase == 1) {
        // The final rattle consumes both random draws before changing area.
        const bool approach = signal == 3 && tick_remaining(state.remaining);
        if (approach) ++state.phase;
        return {.action = approach ? Action::Approach : Action::Wait, .rattle = (signal & 1u) != 0};
    } else if (state.phase == 2 && input.idle) {
        ++state.phase;
        state.strength = 4;
    } else if (state.phase == 3 && signal == 9) {
        state.phase = 0;
        state.remaining = 600;
        return {Action::Board};
    }
    return {};
}

[[nodiscard]] constexpr Effects advance_train(State& state, const Input& input) noexcept {
    if (state.sequence == Sequence::Breakout) return {state.phase == 0 ? Action::Breakout : Action::Wait};
    if (state.sequence == Sequence::Dock) return advance_dock(state);
    return advance_railcar(state, input);
}

[[nodiscard]] constexpr Effects advance_escape(State& state, const Input& input) noexcept {
    if (state.phase == 0) {
        state.phase = input.room_step;
    } else if (state.phase == 50) {
        state.phase = 0;
        return {Action::Leave};
    } else if (state.phase == 13 || state.phase == 23 || state.phase == 33) {
        state.phase = 0;
        return {.action = Action::Resume, .request_delta = 1};
    } else {
        struct Room {
            u32 start, request;
            Action meet, battle;
        };
        constexpr Room rooms[]{{10, 11, Action::MeetEngineer, Action::FightEngineer},
                               {20, 5, Action::MeetForeman, Action::FightForeman},
                               {30, 4, Action::MeetMiners, Action::FightMiners}};
        for (const auto& room : rooms) {
            if (state.phase == room.start && (room.start == 10 || !input.blocked)) {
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
