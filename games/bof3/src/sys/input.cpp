#include "input.hpp"

namespace bof3 {

u32 InputRepeat::step(u32 held, u32 pressed_masked) noexcept {
    if (pressed_masked != 0u) {
        repeat_delay = kInitialDelay;
        repeat_buttons = held;
        return held;
    }
    if ((repeat_buttons & held) != 0u) {
        const u32 next = repeat_delay - 1u;
        repeat_delay = next;
        if (next == 0u) {
            repeat_delay = kRepeatInterval;
            repeat_buttons = held;
            return held;
        }
    }
    return 0u;
}

} // namespace bof3
