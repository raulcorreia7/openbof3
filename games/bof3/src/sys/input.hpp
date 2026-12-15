#pragma once

#include <engine/core/types.hpp>

namespace bof3 {
using namespace engine::types;

// Retail INPUT_GetRepeatedButtons cadence (12-frame initial delay, 3-frame repeat).
struct InputRepeat {
    static constexpr u32 kInitialDelay = 12u;
    static constexpr u32 kRepeatInterval = 3u;

    u32 repeat_delay = 0u;
    u32 repeat_buttons = 0u;

    [[nodiscard]] u32 step(u32 held, u32 pressed_masked) noexcept;
};

} // namespace bof3
