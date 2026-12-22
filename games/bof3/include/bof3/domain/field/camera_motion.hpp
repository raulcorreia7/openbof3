#pragma once

#include <bof3/domain/battle/return_to_field.hpp>
#include <bof3/domain/field/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::field {

inline constexpr u16 kAreaIdDesertMap = 0xBDu;
inline constexpr i32 kCameraBaseDepth = 0x1194;
inline constexpr i32 kCameraScrollTileWrap = 0x200;

inline constexpr i16 kCameraRestAngleVx = -682;
inline constexpr i16 kCameraRestAngleVz = 0x200;
inline constexpr usize kSysThread0StateOffset = 0x60u;
inline constexpr usize kSysThread0SubstateOffset = 0x62u;
inline constexpr usize kSysThread0RequestOffset = 0x80u;

[[nodiscard]] constexpr i32 deg_to_angle(i32 degrees) noexcept {
    return (degrees * 4096) / 360;
}

[[nodiscard]] inline u8 camera_step_axis(u8* area_camera, const u8* camera_bias, u8* orbit_angle, usize axis_offset,
                                         i16 bias_extra, i16 target, i8 step) noexcept {
    if (step != 0) {
        const i32 next_angle = static_cast<i32>(state::read_at<u16>(area_camera, axis_offset)) + static_cast<i32>(step);
        state::write_at<u16>(area_camera, axis_offset, static_cast<u16>(next_angle));
        const bool pending = (step > 0) ? ((next_angle & kAngleMask) < target) : ((next_angle & kAngleMask) > target);
        if (pending) {
            return 1u;
        }
    }
    state::write_at<u16>(area_camera, axis_offset, static_cast<u16>(target));
    const i32 coord = static_cast<i32>(state::read_at<u16>(camera_bias, axis_offset)) + static_cast<i32>(bias_extra);
    state::write_at<u16>(orbit_angle, axis_offset, static_cast<u16>(static_cast<i32>(target) + coord));
    return 0u;
}

inline bool camera_step_angle(i16 degrees, i8 duration, i32* remaining, u8* orbit_origin, u8* orbit_step,
                              u8* area_camera, const u8* scroll_actor, const u8* route_speed_scale) noexcept {
    if (*remaining != 0) {
        *remaining -= 1;
        const i32 next = state::read_at<i32>(orbit_origin, kCameraOrbitZOffset) +
                         state::read_at<i32>(orbit_step, kCameraOrbitZOffset);
        state::write_at<i32>(orbit_origin, kCameraOrbitZOffset, next);
        state::write_at<u16>(area_camera, kCameraAngleZOffset, static_cast<u16>(next >> 16));
        return *remaining != 0;
    }
    const u8 speed = route_speed_scale[scroll_actor[kScrollMoveModeOffset]];
    if (speed == 0u) {
        state::write_at<u16>(area_camera, kCameraAngleZOffset, static_cast<u16>(deg_to_angle(degrees)));
        return false;
    }
    const u8 dir = scroll_actor[kScrollDirectionOffset];
    const u8 base_scale = (dir != 2u && dir != 6u) ? 8u : 4u;
    const u8 scale = static_cast<u8>(base_scale * speed);
    const i32 frames = static_cast<i32>(duration) * (128 / static_cast<i32>(scale));
    const u16 angle_z = state::read_at<u16>(area_camera, kCameraAngleZOffset);
    state::write_at<i32>(orbit_origin, kCameraOrbitZOffset, static_cast<i32>(static_cast<u32>(angle_z) << 16));
    *remaining = frames;
    const i32 delta = ((deg_to_angle(static_cast<i32>(degrees)) - static_cast<i32>(angle_z & 0x7FFu)) * 65536) / frames;
    state::write_at<i32>(orbit_step, kCameraOrbitZOffset, delta);
    return *remaining != 0;
}

[[nodiscard]] constexpr u8 direction_from_delta(i32 dx, i32 dy, u8 fallback) noexcept {
    if (dx < 0 && dy < 0) return 0u;
    if (dx > 0 && dy > 0) return 4u;
    if (dx < 0 && dy > 0) return 6u;
    if (dx > 0 && dy < 0) return 2u;
    if (dx > 0) return 3u;
    if (dx < 0) return 7u;
    if (dy > 0) return 5u;
    if (dy < 0) return 1u;
    return fallback;
}

struct CameraUpdateContext {
    u16 area_id = 0u;
    i32* cam_x = nullptr;
    i32* cam_y = nullptr;
    i32* cam_height = nullptr;
    i16* cam_speed = nullptr;
    i16* cam_height_delta = nullptr;
    u8* cam_moving = nullptr;
    i16* rem_x = nullptr;
    i16* rem_y = nullptr;
    u8* refresh_count = nullptr;
    i32 target_x = 0;
    i32 target_y = 0;
    i16 bundle_scroll = 0;
    void (*reset_hook)() = nullptr;
    void (*update_desert)() = nullptr;
    void (*load_col_next)() = nullptr;
    void (*load_col_prev)() = nullptr;
    void (*load_rows_next)() = nullptr;
    void (*load_rows_prev)() = nullptr;
    void (*cell_index)() = nullptr;
    void (*apply_camera_matrix)() = nullptr;
    void (*draw_ring)() = nullptr;
};

inline bool step_camera_remainders(const CameraUpdateContext& ctx) {
    bool refilled = false;
    if (*ctx.rem_x >= kCameraScrollTileWrap) {
        ctx.load_col_next();
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x - kCameraScrollTileWrap);
        refilled = true;
    }
    if (*ctx.rem_x < -(kCameraScrollTileWrap - 1)) {
        ctx.load_col_prev();
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x + kCameraScrollTileWrap);
        refilled = true;
    }
    if (*ctx.rem_y >= kCameraScrollTileWrap) {
        ctx.load_rows_next();
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y - kCameraScrollTileWrap);
        refilled = true;
    }
    if (*ctx.rem_y < -(kCameraScrollTileWrap - 1)) {
        ctx.load_rows_prev();
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y + kCameraScrollTileWrap);
        refilled = true;
    }
    if (refilled) {
        *ctx.refresh_count = 2;
        ctx.cell_index();
    }
    return refilled;
}

inline void update_camera(const CameraUpdateContext& ctx) {
    if (ctx.area_id == kAreaIdDesertMap) {
        ctx.reset_hook();
        ctx.update_desert();
        return;
    }
    const i32 dist_x = 0x800000 - ((*ctx.cam_x + 1) << 8) - (ctx.target_x & ~0x7FFF);
    if (dist_x != 0) {
        *ctx.cam_moving = 1u;
        const i32 step_x = ((dist_x > 0) ? 1 : -1) * *ctx.cam_speed;
        *ctx.cam_x += step_x;
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x - step_x);
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y - step_x);
    }
    const i32 dist_y = 0x800000 - (*ctx.cam_y << 8) - (ctx.target_y & ~0x7FFF);
    if (dist_y != 0) {
        *ctx.cam_moving = 1u;
        const i32 step_y = ((dist_y > 0) ? 1 : -1) * *ctx.cam_speed;
        *ctx.cam_y += step_y;
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x + step_y);
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y - step_y);
    }
    if (*ctx.cam_moving != 0u) {
        *ctx.cam_height += *ctx.cam_height_delta;
        if (ctx.bundle_scroll == 0) {
            *ctx.rem_y = static_cast<i16>(*ctx.rem_y - *ctx.cam_height_delta * 2);
        }
        *ctx.refresh_count = 2;
        const i32 rx = 0x800000 - ((*ctx.cam_x + 1) << 8) - (ctx.target_x & ~0x7FFF);
        const i32 ry = 0x800000 - (*ctx.cam_y << 8) - (ctx.target_y & ~0x7FFF);
        if ((rx | ry) == 0) {
            *ctx.cam_moving = 0u;
        }
    }
    step_camera_remainders(ctx);
    ctx.apply_camera_matrix();
    if (*ctx.refresh_count != 0u) {
        ctx.draw_ring();
        *ctx.refresh_count = static_cast<u8>(*ctx.refresh_count - 1u);
    }
}

inline void camera_look_update(u16 game_entry_substate, const u8* area_camera, u8* sys_thread0,
                               state::VoidFn orbit_by_pad, state::VoidFn ease_to_rest,
                               state::VoidFn run_loading_frame) {
    if (game_entry_substate == 0u) {
        orbit_by_pad();
    } else {
        ease_to_rest();
        if (state::read_at<i16>(area_camera, kCameraAngleXOffset) == kCameraRestAngleVx &&
            state::read_at<i16>(area_camera, kCameraAngleZOffset) == kCameraRestAngleVz) {
            state::write_at<u8>(sys_thread0, kSysThread0RequestOffset, battle::kGameRequestIdle);
            state::write_at<u16>(sys_thread0, kSysThread0StateOffset, battle::kGameModeField);
            state::write_at<u16>(sys_thread0, kSysThread0SubstateOffset, 0u);
        }
    }
    run_loading_frame();
}

} // namespace bof3::domain::field
