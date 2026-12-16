#pragma once

#include <bof3/woods_triggers.hpp>

#include <cmath>
#include <cstdint>

namespace bof3::compat {

struct WoodsTrigger {
    unsigned scene{};
    unsigned sub_step{};
    unsigned warp_area{};
    float warp_x{};
    float warp_y{};
    unsigned warp_facing{};
    unsigned set_flag{};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const WoodsTrigger&) const = default;
};

constexpr WoodsTrigger woods_result(WoodsEvent event) noexcept {
    return {event.scene,       event.sub_step, event.warp_area,   event.warp_x,       event.warp_y,
            event.warp_facing, event.set_flag, event.blocks_step, event.script_active};
}

constexpr WoodsTrigger portable_woods_step_fixed(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags) {
    return woods_result(WoodsTriggers::test(WoodsTriggers::defaults, {area, x / 65536.0, y / 65536.0, -1, flags}));
}

constexpr WoodsTrigger portable_woods_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                           std::uint64_t flags) {
    return woods_result(WoodsTriggers::test(WoodsTriggers::defaults, {area & 65535u, static_cast<double>(cell_x & 255u),
                                                                      static_cast<double>(cell_y & 255u),
                                                                      static_cast<int>(facing & 255u), flags}));
}

constexpr WoodsTrigger portable_woods_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_woods_step_fixed(area, static_cast<std::int32_t>(x * 65536.f),
                                     static_cast<std::int32_t>(y * 65536.f), flags);
}

#ifdef COMPAT_NATIVE_WOODS
struct NativeWoodsResult {
    unsigned scene;
    unsigned sub_step;
    unsigned warp_area;
    std::int32_t warp_x;
    std::int32_t warp_y;
    unsigned warp_facing;
    unsigned set_flag;
    unsigned blocked;
    unsigned script_active;
};

extern "C" NativeWoodsResult compat_woods_step(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags);
extern "C" NativeWoodsResult compat_woods_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing,
                                               std::uint64_t flags);

inline WoodsTrigger woods_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    const auto r =
        compat_woods_step(area, static_cast<std::int32_t>(x * 65536.f), static_cast<std::int32_t>(y * 65536.f), flags);
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<float>(r.warp_x) / 65536.f,
            static_cast<float>(r.warp_y) / 65536.f,
            r.warp_facing,
            r.set_flag,
            r.blocked != 0,
            r.script_active != 0};
}

inline WoodsTrigger woods_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing, std::uint64_t flags) {
    const auto r = compat_woods_cell(area, cell_x, cell_y, facing, flags);
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<float>(r.warp_x) / 65536.f,
            static_cast<float>(r.warp_y) / 65536.f,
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
