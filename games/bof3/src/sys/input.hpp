#pragma once

#include <bof3/repeat_binding.hpp>
#include <bof3/types.hpp>

namespace bof3 {

// Menu delays count polls while at least one of the original buttons remains held.
struct InputRepeat {
    static constexpr u32 kDefaultDelayFrames = 12u;
    static constexpr u32 kDefaultIntervalFrames = 3u;

    struct Cadence {
        u32 delay{kDefaultDelayFrames}, interval{kDefaultIntervalFrames};
    } cadence;

    u32 repeat_delay = 0u;
    u32 repeat_buttons = 0u;

    [[nodiscard]] u32 Step(u32 held, u32 pressed_masked) noexcept;
    [[nodiscard]] RepeatBinding Controls() noexcept;
};

} // namespace bof3
