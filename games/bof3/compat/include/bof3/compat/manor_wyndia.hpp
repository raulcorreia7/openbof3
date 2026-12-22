#pragma once

#include <bof3/compat/manor_triggers.hpp>
#include <bof3/compat/wyndia_triggers.hpp>

namespace bof3::compat {

#ifdef COMPAT_NATIVE_MANOR_WYNDIA
struct NativeManorResult {
    u32 scene;
    u32 sub_step;
    u32 warp_area;
    i32 warp_x;
    i32 warp_y;
    u32 warp_facing;
    u32 set_flag;
    u32 message_id;
    u32 blocked;
    u32 script_active;
};

extern "C" NativeManorResult compat_manor_step(u32 area, u32 cell_type, u32 party_size, u32 script_var1, i32 x, i32 y,
                                               u64 flags);
extern "C" NativeManorResult compat_wyndia_step(u32 area, u32 cell_type, i32 x, i32 y, u64 flags);
extern "C" NativeManorResult compat_wyndia_arrive(u32 area, i32 x, i32 y, u64 flags);
extern "C" NativeManorResult compat_wyndia_cell(u32 area, u32 cell_x, u32 cell_y, u32 facing);

inline ManorTrigger unpack_manor_result(const NativeManorResult& r) noexcept {
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<f32>(r.warp_x) / 65536.f,
            static_cast<f32>(r.warp_y) / 65536.f,
            r.warp_facing,
            r.set_flag,
            r.message_id,
            r.blocked != 0,
            r.script_active != 0};
}

inline ManorTrigger manor_step(u32 area, u32 cell_type, u32 party_size, u32 script_var1, f32 x, f32 y, u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_manor_result(compat_manor_step(area, cell_type, party_size, script_var1,
                                                 static_cast<i32>(x * 65536.f), static_cast<i32>(y * 65536.f), flags));
}

inline ManorTrigger wyndia_step(u32 area, u32 cell_type, f32 x, f32 y, u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_manor_result(
        compat_wyndia_step(area, cell_type, static_cast<i32>(x * 65536.f), static_cast<i32>(y * 65536.f), flags));
}

inline ManorTrigger wyndia_arrive(u32 area, f32 x, f32 y, u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_manor_result(
        compat_wyndia_arrive(area, static_cast<i32>(x * 65536.f), static_cast<i32>(y * 65536.f), flags));
}

inline ManorTrigger wyndia_cell(u32 area, u32 cell_x, u32 cell_y, u32 facing) {
    return unpack_manor_result(compat_wyndia_cell(area, cell_x, cell_y, facing));
}
#else
inline constexpr auto manor_step = portable_manor_step;
inline constexpr auto wyndia_step = portable_wyndia_step;
inline constexpr auto wyndia_arrive = portable_wyndia_arrive;
inline constexpr auto wyndia_cell = portable_wyndia_cell;
#endif

} // namespace bof3::compat
