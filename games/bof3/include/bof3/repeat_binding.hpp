#pragma once

#include <bof3/types.hpp>

#include <cstdint>

namespace bof3 {

// Menus poll held buttons at their own cadence.
struct RepeatBinding {
    void* world{};
    u32 (*repeat)(void*, u32 held, u32 pressed) noexcept {};
    void (*reset)(void*, bool clear_delay) noexcept {};

    [[nodiscard]] bool valid() const noexcept { return world && repeat && reset; }
};

} // namespace bof3
