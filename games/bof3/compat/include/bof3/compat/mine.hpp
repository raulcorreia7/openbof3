#pragma once

#include <bof3/types.hpp>

#include <cmath>

namespace bof3::compat {

struct MineTrigger {
    u32 scene{};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const MineTrigger&) const = default;
};

// SCENA00 entry 08 schedules capture without consuming the step. Escape
// also raises both script-active flags and blocks the attempted movement.
constexpr MineTrigger portable_mine_step(u32 area, u32 room, f32 x, bool met_miner, bool escaped) {
    if (area == 2 && met_miner && x >= 43.f && x < 44.f) return {7, false, false};
    if (area == 24 && room == 0 && !escaped && x >= 20.f && x < 21.f) return {6, true, true};
    return {};
}

#ifdef COMPAT_NATIVE_MINE
extern "C" u32 compat_mine_step(u32 area, u32 room, i32 x, u32 flags);

inline MineTrigger mine_step(u32 area, u32 room, f32 x, bool met_miner, bool escaped) {
    // Limit only the conversion to retail's signed 16.16 domain.
    if (!std::isfinite(x) || x < 0.f || x >= 32768.f) return {};
    const auto fixed = static_cast<i32>(x * 65536.f);
    const u32 flags = (met_miner ? 64u : 0u) | (escaped ? 128u : 0u);
    const auto result = compat_mine_step(area, room, fixed, flags);
    return {result & 255u, (result & 256u) != 0, (result & 512u) != 0};
}
#else
inline constexpr auto mine_step = portable_mine_step;
#endif

} // namespace bof3::compat
