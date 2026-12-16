#include <bof3/session.hpp>

#include "console/bus/console.h"

// Called synchronously by the original input consumers on the running game fiber.
extern "C" int session_repeat(unsigned held, unsigned pressed) noexcept {
    const auto& controls = *psx::ActiveConsole()->controls;
    return static_cast<int>(controls.repeat(controls.world, held, pressed));
}

extern "C" void session_repeat_reset(int clear_delay) noexcept {
    const auto& controls = *psx::ActiveConsole()->controls;
    controls.reset(controls.world, clear_delay != 0);
}
