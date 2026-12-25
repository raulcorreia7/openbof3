#pragma once

// [bof3:dauna_mine.cage_escape] Source: SCENA00 (emi/scenario/scena00/00 :: Scene_RunCageEscape)
#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Train cage script. Timers and streaks are shared with the area program, which
// can replace the whole state on load or between two controller samples.
struct CageEscape {
    enum Phase : u8 { Enter = 0, Settle = 3, Prompt = 4, Rock = 5, Shake = 6, AwaitDrop = 7, Fade = 8, Leave = 9 };

    struct Rules {
        static constexpr u32 kDefaultSettleTicks = 60u;
        static constexpr u32 kDefaultTimeoutTicks = 900u;
        static constexpr u32 kDefaultResetAfterTicks = 21u;
        static constexpr u32 kDefaultRequiredPresses = 31u;
        u32 settle{kDefaultSettleTicks}, timeout{kDefaultTimeoutTicks}, reset_after{kDefaultResetAfterTicks},
            presses{kDefaultRequiredPresses};
    } rules;

    static constexpr u32 kSignalStart = 16u;
    static constexpr u32 kSignalPrompt = 17u;
    static constexpr u32 kSignalTilt = 18u;
    static constexpr u32 kSignalShake = 19u;
    static constexpr u32 kSignalAwaitDrop = 21u;
    static constexpr u32 kSignalFade = 23u;
    static constexpr u32 kRattleIntervalFrames = 4u;
    static constexpr u32 kFacingCycleCount = 4u;

    struct State {
        u32 phase{}, timer{}, taps{}, idle{}, signal{};
    } state{};

    struct Input {
        u32 frame{}, facing{};
        bool window_idle{}, up{}, right{}, down{}, left{};
        i32 direction{-1}; // Negative when the room has no script for this combination.
        u32 (*increment)(u32) noexcept = [](u32 value) noexcept { return value + 1; };
    };

    struct Cue {
        enum Kind : u8 { None, Start, Tilt, Rattle, FadeOut, Woods } kind{};
        State during{};
        i32 x{}, y{}, direction{-1};
        bool clear_before{}, clear_after{}, won{};
    };

    [[nodiscard]] Cue Advance(const Input& input) noexcept {
        Cue cue{};
        switch (state.phase) {
        case Enter:
            if (Expired()) {
                state.signal = kSignalStart;
                cue = {Cue::Start, state};
                state.timer = rules.settle;
                state.phase = Settle;
            }
            break;
        case Settle:
            if (state.timer) {
                --state.timer;
            } else {
                state.signal = kSignalPrompt;
                state.phase = Prompt;
                state.timer = rules.timeout;
            }
            break;
        case Prompt:
        case Rock:
            return Press(input);
        case Shake:
            cue = {Cue::Rattle, state};
            if (input.frame % kRattleIntervalFrames == 0)
                cue.direction = static_cast<i32>((input.facing + 1) % kFacingCycleCount);
            if (state.signal == kSignalAwaitDrop) {
                cue.clear_after = true;
                state.phase = AwaitDrop;
            }
            break;
        case AwaitDrop:
            if (state.signal == kSignalFade) state.phase = Fade;
            break;
        case Fade:
            cue = {Cue::FadeOut, state};
            state.phase = Leave;
            break;
        case Leave:
            if (input.window_idle) cue = {Cue::Woods, state};
            break;
        default:
            break;
        }
        return cue;
    }

private:
    bool Expired() noexcept {
        if (state.timer) --state.timer;
        return state.timer == 0;
    }

    Cue Press(const Input& input) noexcept {
        const bool pressed = input.up || input.right || input.down || input.left;
        const i32 x = static_cast<i32>(input.right) - static_cast<i32>(input.left);
        const i32 y = static_cast<i32>(input.down) - static_cast<i32>(input.up);
        if (state.phase == Prompt) {
            if (!Expired() && !pressed) return {};
            state.taps = state.idle = 0;
            state.signal = kSignalTilt;
            const Cue start{Cue::Tilt, state, x, y};
            state.phase = Rock;
            state.timer = rules.timeout;
            return start;
        }

        // Every directional edge counts, even when opposite directions cancel.
        Cue cue{.clear_before = true};
        if (pressed) {
            state.idle = 0;
            state.taps = input.increment(state.taps);
            cue = {Cue::Tilt, state, x, y, input.direction, true};
        } else {
            state.idle = input.increment(state.idle);
            if (state.idle >= rules.reset_after) state.taps = state.idle = 0;
        }
        cue.won = state.taps >= rules.presses;
        if (cue.won || Expired()) {
            state.timer = 0;
            state.signal = kSignalShake;
            state.phase = Shake;
        }
        return cue;
    }
};

} // namespace bof3
