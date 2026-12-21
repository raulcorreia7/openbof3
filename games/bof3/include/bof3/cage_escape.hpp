#pragma once

#include <cstdint>

namespace bof3 {

// Train cage script. Timers and streaks are shared with the area program, which
// can replace the whole state on load or between two controller samples.
struct CageEscape {
    enum Phase : std::uint8_t {
        Enter = 0,
        Settle = 3,
        Prompt = 4,
        Rock = 5,
        Shake = 6,
        AwaitDrop = 7,
        Fade = 8,
        Leave = 9
    };

    struct Rules {
        unsigned settle{60}, timeout{900}, reset_after{21}, presses{31};
    } rules;

    struct State {
        unsigned phase{}, timer{}, taps{}, idle{}, signal{};
    } state{};

    struct Input {
        unsigned frame{}, facing{};
        bool window_idle{}, up{}, right{}, down{}, left{};
        int direction{-1}; // Negative when the room has no script for this combination.
        unsigned (*increment)(unsigned) noexcept = [](unsigned value) noexcept { return value + 1; };
    };

    struct Cue {
        enum Kind : std::uint8_t { None, Start, Tilt, Rattle, FadeOut, Woods } kind{};
        State during{};
        int x{}, y{}, direction{-1};
        bool clear_before{}, clear_after{}, won{};
    };

    [[nodiscard]] Cue advance(const Input& input) noexcept {
        Cue cue{};
        switch (state.phase) {
        case Enter:
            if (expired()) {
                state.signal = 16;
                cue = {Cue::Start, state};
                state.timer = rules.settle;
                state.phase = Settle;
            }
            break;
        case Settle:
            if (state.timer) {
                --state.timer;
            } else {
                state.signal = 17;
                state.phase = Prompt;
                state.timer = rules.timeout;
            }
            break;
        case Prompt:
        case Rock:
            return press(input);
        case Shake:
            cue = {Cue::Rattle, state};
            if (input.frame % 4 == 0) cue.direction = static_cast<int>((input.facing + 1) % 4);
            if (state.signal == 21) {
                cue.clear_after = true;
                state.phase = AwaitDrop;
            }
            break;
        case AwaitDrop:
            if (state.signal == 23) state.phase = Fade;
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
    bool expired() noexcept {
        if (state.timer) --state.timer;
        return state.timer == 0;
    }

    Cue press(const Input& input) noexcept {
        const bool pressed = input.up || input.right || input.down || input.left;
        const int x = static_cast<int>(input.right) - static_cast<int>(input.left);
        const int y = static_cast<int>(input.down) - static_cast<int>(input.up);
        if (state.phase == Prompt) {
            if (!expired() && !pressed) return {};
            state.taps = state.idle = 0;
            state.signal = 18;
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
        if (cue.won || expired()) {
            state.timer = 0;
            state.signal = 19;
            state.phase = Shake;
        }
        return cue;
    }
};

} // namespace bof3
