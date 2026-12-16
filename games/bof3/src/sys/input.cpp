#include "input.hpp"

namespace bof3 {

std::uint32_t InputRepeat::step(std::uint32_t held, std::uint32_t pressed_masked) noexcept {
    if (pressed_masked != 0u) {
        repeat_delay = cadence.delay;
        repeat_buttons = held;
        return held;
    }
    if ((repeat_buttons & held) != 0u) {
        const std::uint32_t next = repeat_delay - 1u;
        repeat_delay = next;
        if (next == 0u) {
            repeat_delay = cadence.interval;
            repeat_buttons = held;
            return held;
        }
    }
    return 0u;
}

SessionControls InputRepeat::controls() noexcept {
    return {
        this,
        [](void* owner, std::uint32_t held, std::uint32_t pressed) noexcept {
            return static_cast<InputRepeat*>(owner)->step(held, pressed);
        },
        [](void* owner, bool clear_delay) noexcept {
            auto& repeat = *static_cast<InputRepeat*>(owner);
            repeat.repeat_buttons = 0;
            if (clear_delay) repeat.repeat_delay = 0;
        },
    };
}

} // namespace bof3
