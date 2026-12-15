#pragma once

#include <cstdint>

namespace bof3::compat {

// Retail PS1 pad bit masks (src/engine/input/pad/pad.h)
inline constexpr std::uint16_t kPadL2 = 0x0001u;
inline constexpr std::uint16_t kPadR2 = 0x0002u;
inline constexpr std::uint16_t kPadL1 = 0x0004u;
inline constexpr std::uint16_t kPadR1 = 0x0008u;
inline constexpr std::uint16_t kPadRup = 0x0010u;
inline constexpr std::uint16_t kPadRright = 0x0020u;
inline constexpr std::uint16_t kPadRdown = 0x0040u;
inline constexpr std::uint16_t kPadRleft = 0x0080u;
inline constexpr std::uint16_t kPadSelect = 0x0100u;
inline constexpr std::uint16_t kPadStart = 0x0800u;
inline constexpr std::uint16_t kPadLup = 0x1000u;
inline constexpr std::uint16_t kPadLright = 0x2000u;
inline constexpr std::uint16_t kPadLdown = 0x4000u;
inline constexpr std::uint16_t kPadLleft = 0x8000u;
inline constexpr std::uint16_t kPadDirectional = kPadLup | kPadLright | kPadLdown | kPadLleft;

// Native port of INPUT_GetRepeatedButtons (src/engine/input/pad/input_repeated_buttons.c).
// Initial press fires immediately with a 12-frame hold delay; subsequent repeats fire every 3 frames.
struct InputRepeatOracle {
    static constexpr std::uint16_t kInitialDelay = 12u;
    static constexpr std::uint16_t kRepeatInterval = 3u;

    std::uint16_t repeat_delay = 0u;
    std::uint16_t repeat_buttons = 0u;

    [[nodiscard]] constexpr std::uint16_t step(std::uint16_t held, std::uint16_t pressed_masked) noexcept {
        if (pressed_masked != 0u) {
            repeat_delay = kInitialDelay;
            repeat_buttons = held;
            return held;
        }
        if ((repeat_buttons & held) != 0u) {
            const std::uint16_t next = static_cast<std::uint16_t>(repeat_delay - 1u);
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
