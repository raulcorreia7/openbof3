#pragma once

#include <bof3/repeat_binding.hpp>

namespace bof3 {

// Menu delays count polls while at least one of the original buttons remains held.
struct InputRepeat {
    struct Cadence {
        std::uint32_t delay{12}, interval{3};
    } cadence;

    std::uint32_t repeat_delay = 0u;
    std::uint32_t repeat_buttons = 0u;

    [[nodiscard]] std::uint32_t step(std::uint32_t held, std::uint32_t pressed_masked) noexcept;
    [[nodiscard]] RepeatBinding controls() noexcept;
};

} // namespace bof3
