#pragma once

#include <bof3/types.hpp>
#include <bof3/woods_triggers.hpp>

#include <cmath>

namespace bof3::compat {

struct WoodsTrigger {
    u32 scene{};
    u32 sub_step{};
    u32 warp_area{};
    f32 warp_x{};
    f32 warp_y{};
    u32 warp_facing{};
    u32 set_flag{};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const WoodsTrigger&) const = default;
};

constexpr WoodsTrigger woods_result(WoodsEvent event) noexcept {
    return {event.scene,       event.sub_step, event.warp_area,   event.warp_x,       event.warp_y,
            event.warp_facing, event.set_flag, event.blocks_step, event.script_active};
}

constexpr WoodsTrigger portable_woods_step_fixed(u32 area, i32 x, i32 y, u64 flags) {
    return woods_result(WoodsTriggers::test(WoodsTriggers::defaults, {area, x / 65536.0, y / 65536.0, -1, flags}));
}

constexpr WoodsTrigger portable_woods_cell(u32 area, u32 cell_x, u32 cell_y, u32 facing, u64 flags) {
    return woods_result(WoodsTriggers::test(WoodsTriggers::defaults,
                                            {area & 65535u, static_cast<f64>(cell_x & 255u),
                                             static_cast<f64>(cell_y & 255u), static_cast<i32>(facing & 255u), flags}));
}

constexpr WoodsTrigger portable_woods_step(u32 area, f32 x, f32 y, u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_woods_step_fixed(area, static_cast<i32>(x * 65536.f), static_cast<i32>(y * 65536.f), flags);
}

#ifdef COMPAT_NATIVE_WOODS
struct NativeWoodsResult {
    u32 scene;
    u32 sub_step;
    u32 warp_area;
    i32 warp_x;
    i32 warp_y;
    u32 warp_facing;
    u32 set_flag;
    u32 blocked;
    u32 script_active;
};

extern "C" NativeWoodsResult compat_woods_step(u32 area, i32 x, i32 y, u64 flags);
extern "C" NativeWoodsResult compat_woods_cell(u32 area, u32 cell_x, u32 cell_y, u32 facing, u64 flags);

inline WoodsTrigger woods_step(u32 area, f32 x, f32 y, u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    const auto r = compat_woods_step(area, static_cast<i32>(x * 65536.f), static_cast<i32>(y * 65536.f), flags);
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<f32>(r.warp_x) / 65536.f,
            static_cast<f32>(r.warp_y) / 65536.f,
            r.warp_facing,
            r.set_flag,
            r.blocked != 0,
            r.script_active != 0};
}

inline WoodsTrigger woods_cell(u32 area, u32 cell_x, u32 cell_y, u32 facing, u64 flags) {
    const auto r = compat_woods_cell(area, cell_x, cell_y, facing, flags);
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<f32>(r.warp_x) / 65536.f,
            static_cast<f32>(r.warp_y) / 65536.f,
            r.warp_facing,
            r.set_flag,
            r.blocked != 0,
            r.script_active != 0};
}
#else
inline constexpr auto woods_step = portable_woods_step;
inline constexpr auto woods_cell = portable_woods_cell;
#endif

} // namespace bof3::compat
