#pragma once

#include <bof3/types.hpp>

#include <cstdint>

namespace bof3::compat {

// Retail PS1 pad bit masks (src/engine/input/pad/pad.h)
inline constexpr u16 kPadL2 = 0x0001u;
inline constexpr u16 kPadR2 = 0x0002u;
inline constexpr u16 kPadL1 = 0x0004u;
inline constexpr u16 kPadR1 = 0x0008u;
inline constexpr u16 kPadRup = 0x0010u;
inline constexpr u16 kPadRright = 0x0020u;
inline constexpr u16 kPadRdown = 0x0040u;
inline constexpr u16 kPadRleft = 0x0080u;
inline constexpr u16 kPadSelect = 0x0100u;
inline constexpr u16 kPadStart = 0x0800u;
inline constexpr u16 kPadLup = 0x1000u;
inline constexpr u16 kPadLright = 0x2000u;
inline constexpr u16 kPadLdown = 0x4000u;
inline constexpr u16 kPadLleft = 0x8000u;
inline constexpr u16 kPadDirectional = kPadLup | kPadLright | kPadLdown | kPadLleft;

// Native port of INPUT_GetRepeatedButtons (src/engine/input/pad/input_repeated_buttons.c).
// Initial press fires immediately with a 12-frame hold delay; subsequent repeats fire every 3 frames.
struct InputRepeatOracle {
    static constexpr u16 kInitialDelay = 12u;
    static constexpr u16 kRepeatInterval = 3u;

    u16 repeat_delay = 0u;
    u16 repeat_buttons = 0u;

    [[nodiscard]] constexpr u16 step(u16 held, u16 pressed_masked) noexcept {
        if (pressed_masked != 0u) {
            repeat_delay = kInitialDelay;
            repeat_buttons = held;
            return held;
        }
        if ((repeat_buttons & held) != 0u) {
            const auto next = static_cast<u16>(repeat_delay - 1u);
            repeat_delay = next;
            if (next == 0u) {
                repeat_delay = kRepeatInterval;
                repeat_buttons = held;
                return held;
            }
        }
        return 0u;
    }
};

} // namespace bof3::compat
