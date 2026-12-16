#pragma once

#include <cstdint>

namespace bof3 {

// Menus poll held buttons at their own cadence.
struct RepeatBinding {
    void* world{};
    std::uint32_t (*repeat)(void*, std::uint32_t held, std::uint32_t pressed) noexcept {};
    void (*reset)(void*, bool clear_delay) noexcept {};

    [[nodiscard]] bool valid() const noexcept { return world && repeat && reset; }
};

} // namespace bof3
