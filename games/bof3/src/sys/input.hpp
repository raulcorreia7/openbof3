#pragma once

#include <bof3/session.hpp>

namespace bof3 {

// Retail INPUT_GetRepeatedButtons cadence (12-frame initial delay, 3-frame repeat).
struct InputRepeat {
    static constexpr std::uint32_t kInitialDelay = 12u;
    static constexpr std::uint32_t kRepeatInterval = 3u;

    std::uint32_t repeat_delay = 0u;
    std::uint32_t repeat_buttons = 0u;

    [[nodiscard]] std::uint32_t step(std::uint32_t held, std::uint32_t pressed_masked) noexcept;
    [[nodiscard]] SessionControls controls() noexcept;
};

} // namespace bof3
