#include <bof3/sim/field/field_camera.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bof3::sim_field {
namespace {

[[nodiscard]] constexpr i32 DivSafe(i32 num, i32 den) noexcept {
    return den != 0 ? num / den : 0;
}

[[nodiscard]] std::array<std::array<f64, 3u>, 3u> BuildRotationMatrix(CameraAngle3 a) noexcept {
    constexpr f64 kScale = (2.0 * std::numbers::pi) / static_cast<f64>(kCameraAngleCircle);
    const f64 rx = static_cast<f64>(a.vx) * kScale;
    const f64 ry = static_cast<f64>(a.vy) * kScale;
    const f64 rz = static_cast<f64>(a.vz) * kScale;

    const f64 cx = std::cos(rx);
    const f64 sx = std::sin(rx);
    const f64 cy = std::cos(ry);
    const f64 sy = std::sin(ry);
    const f64 cz = std::cos(rz);
    const f64 sz = std::sin(rz);

    // PS1 RotMatrix Z*Y*X order.
    return {{
        {cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz},
        {cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz},
        {-sy, sx * cy, cx * cy},
    }};
}

} // namespace

void FieldCamera::Reset(i32 scroll_x_fixed, i32 scroll_y_fixed, i16 ground_height) noexcept {
    m_state = FieldCameraState{};
    m_state.scroll_x_fixed = scroll_x_fixed;
    m_state.scroll_y_fixed = scroll_y_fixed;
    // Match exact initial camera coordinates so dist == 0 at rest:
    // dist_x = 0x800000 - ((cam_x + 1) << 8) - (scroll_x & ~0x7FFF) == 0
    // dist_y = 0x800000 - (cam_y << 8) - (scroll_y & ~0x7FFF) == 0
    const i32 sx = scroll_x_fixed & ~0x7FFF;
    const i32 sy = scroll_y_fixed & ~0x7FFF;
    m_state.cam_x = ((0x800000 - sx) >> 8) - 1;
    m_state.cam_y = (0x800000 - sy) >> 8;
    m_state.height = ground_height;
    m_state.previous_angle = m_state.angle;
    m_state.orbit_angle = m_state.angle;
}

void FieldCamera::ConfigureWalkScroll(i32 actor_x_fixed, i32 actor_y_fixed, i32 vel_x, i32 vel_y, i32 vel_z, u8 timer,
                                      u8 facing, u8 speed_index) noexcept {
    const i16 base_speed = (facing == 2u || facing == 6u) ? 4 : 8;
    const u8 scale = speed_index < kRouteSpeedScaleCount ? kRouteSpeedScale[speed_index] : 0u;
    m_state.speed = static_cast<i16>(base_speed * static_cast<i16>(scale));
    m_state.scroll_x_fixed = actor_x_fixed + vel_x * static_cast<i32>(timer);
    m_state.scroll_y_fixed = actor_y_fixed + vel_y * static_cast<i32>(timer);
    m_state.height_delta = static_cast<i16>(vel_z);
}

void FieldCamera::AdvanceScrollHeight(i16 new_height, bool map_scroll_flag_nonzero) noexcept {
    if (!map_scroll_flag_nonzero) {
        m_state.tile_rem_y = static_cast<i16>(m_state.tile_rem_y - (new_height - m_state.height) * 2);
    }
    m_state.height = new_height;
    m_state.refresh_count = 2u;
}

CameraStepResult FieldCamera::Step(bool map_scroll_flag_nonzero) noexcept {
    CameraStepResult res{};

    TickPan(res.pan_finished);
    TickShake();

    const i32 dist_x = 0x800000 - ((m_state.cam_x + 1) << 8) - (m_state.scroll_x_fixed & ~0x7FFF);
    if (dist_x != 0) {
        m_state.moving = true;
        const i32 dir = dist_x > 0 ? 1 : -1;
        const i32 step_x = dir * static_cast<i32>(m_state.speed);
        m_state.cam_x += step_x;
        m_state.tile_rem_x = static_cast<i16>(m_state.tile_rem_x - step_x);
        m_state.tile_rem_y = static_cast<i16>(m_state.tile_rem_y - step_x);
    }

    const i32 dist_y = 0x800000 - (m_state.cam_y << 8) - (m_state.scroll_y_fixed & ~0x7FFF);
    if (dist_y != 0) {
        m_state.moving = true;
        const i32 dir = dist_y > 0 ? 1 : -1;
        const i32 step_y = dir * static_cast<i32>(m_state.speed);
        m_state.cam_y += step_y;
        m_state.tile_rem_x = static_cast<i16>(m_state.tile_rem_x + step_y);
        m_state.tile_rem_y = static_cast<i16>(m_state.tile_rem_y - step_y);
    }

    if (m_state.moving) {
        m_state.height += static_cast<i32>(m_state.height_delta);
        if (!map_scroll_flag_nonzero) {
            m_state.tile_rem_y = static_cast<i16>(m_state.tile_rem_y - m_state.height_delta * 2);
        }
        m_state.refresh_count = 2u;
        const i32 rem_x = 0x800000 - ((m_state.cam_x + 1) << 8) - (m_state.scroll_x_fixed & ~0x7FFF);
        const i32 rem_y = 0x800000 - (m_state.cam_y << 8) - (m_state.scroll_y_fixed & ~0x7FFF);
        if ((rem_x | rem_y) == 0) m_state.moving = false;
    }

    if (m_state.tile_rem_x >= kCameraTileWrapThreshold) {
        res.col_next_refill = true;
        m_state.refresh_count = 2u;
        m_state.tile_rem_x = static_cast<i16>(m_state.tile_rem_x - kCameraTileWrapThreshold);
    }
    if (m_state.tile_rem_x < -(kCameraTileWrapThreshold - 1)) {
        res.col_prev_refill = true;
        m_state.refresh_count = 2u;
        m_state.tile_rem_x = static_cast<i16>(m_state.tile_rem_x + kCameraTileWrapThreshold);
    }
    if (m_state.tile_rem_y >= kCameraTileWrapThreshold) {
        res.row_next_refill = true;
        m_state.refresh_count = 2u;
        m_state.tile_rem_y = static_cast<i16>(m_state.tile_rem_y - kCameraTileWrapThreshold);
    }
    if (m_state.tile_rem_y < -(kCameraTileWrapThreshold - 1)) {
        res.row_prev_refill = true;
        m_state.refresh_count = 2u;
        m_state.tile_rem_y = static_cast<i16>(m_state.tile_rem_y + kCameraTileWrapThreshold);
    }

    if (m_state.angle != m_state.previous_angle) {
        res.angle_changed = true;
        m_state.refresh_count = 3u;
        m_state.previous_angle = m_state.angle;
    }

    const auto rot = BuildRotationMatrix(m_state.angle);
    const f64 vx = static_cast<f64>(static_cast<i16>(static_cast<u32>(m_state.cam_x) >> 1u));
    const f64 vy = static_cast<f64>(static_cast<i16>(static_cast<u32>(m_state.cam_y) >> 1u));
    const f64 vz = static_cast<f64>(static_cast<i16>(static_cast<u32>(m_state.height) >> 1u));

    const i32 tx = static_cast<i32>(std::llround(rot[0u][0u] * vx + rot[0u][1u] * vy + rot[0u][2u] * vz));
    const i32 ty = static_cast<i32>(std::llround(rot[1u][0u] * vx + rot[1u][1u] * vy + rot[1u][2u] * vz));
    const i32 tz = static_cast<i32>(std::llround(rot[2u][0u] * vx + rot[2u][1u] * vy + rot[2u][2u] * vz));

    res.translation_x = tx + m_state.offset_x + m_state.shake.offset_x;
    res.translation_y = ty + m_state.offset_y + m_state.shake.offset_y;
    res.translation_z = tz + m_state.offset_z + m_state.shake.offset_z + kCameraBaseDepthZ;
    res.moving = m_state.moving;

    if (m_state.refresh_count != 0u) --m_state.refresh_count;
    return res;
}

u8 FieldCamera::StepX(i16 target, i8 step) noexcept {
    if (step != 0) {
        const i32 next = static_cast<i32>(static_cast<u16>(m_state.angle.vx)) + static_cast<i32>(step);
        m_state.angle.vx = static_cast<i16>(next);
        if (step > 0) {
            if ((next & kCameraAngleMask) < target) return 1u;
        } else {
            if ((next & kCameraAngleMask) > target) return 1u;
        }
    }
    m_state.angle.vx = target;
    m_state.orbit_angle.vx = static_cast<i16>(target + static_cast<i32>(static_cast<u16>(m_state.bias.vx)) + 682);
    return 0u;
}

u8 FieldCamera::StepY(i16 target, i8 step) noexcept {
    if (step != 0) {
        const i32 next = static_cast<i32>(static_cast<u16>(m_state.angle.vy)) + static_cast<i32>(step);
        m_state.angle.vy = static_cast<i16>(next);
        if (step > 0) {
            if ((next & kCameraAngleMask) < target) return 1u;
        } else {
            if ((next & kCameraAngleMask) > target) return 1u;
        }
    }
    m_state.angle.vy = target;
    m_state.orbit_angle.vy = static_cast<i16>(target + m_state.bias.vy);
    return 0u;
}

u8 FieldCamera::StepZ(i16 target, i8 step) noexcept {
    if (step != 0) {
        const i32 next = static_cast<i32>(static_cast<u16>(m_state.angle.vz)) + static_cast<i32>(step);
        m_state.angle.vz = static_cast<i16>(next);
        if (step > 0) {
            if ((next & kCameraAngleMask) < target) return 1u;
        } else {
            if ((next & kCameraAngleMask) > target) return 1u;
        }
    }
    m_state.angle.vz = target;
    m_state.orbit_angle.vz =
        static_cast<i16>(target + static_cast<i32>(static_cast<u16>(m_state.bias.vz)) - kCameraAngle45);
    return 0u;
}

u8 FieldCamera::TurnX(i16 target_degrees, i8 step_degrees) noexcept {
    return StepX(static_cast<i16>(DegreesToAngleUnits(target_degrees) & kCameraAngleMask),
                 static_cast<i8>(DegreesToAngleUnits(step_degrees)));
}

u8 FieldCamera::TurnY(i16 target_degrees, i8 step_degrees) noexcept {
    return StepY(static_cast<i16>(DegreesToAngleUnits(target_degrees) & kCameraAngleMask),
                 static_cast<i8>(DegreesToAngleUnits(step_degrees)));
}

u8 FieldCamera::TurnZ(i16 target_degrees, i8 step_degrees) noexcept {
    return StepZ(static_cast<i16>(DegreesToAngleUnits(target_degrees) & kCameraAngleMask),
                 static_cast<i8>(DegreesToAngleUnits(step_degrees)));
}

void FieldCamera::BeginPanAngle(CameraAngle3 target, u8 frames) noexcept {
    auto& p = m_state.pan;
    p.active = true;
    p.with_zoom = false;
    p.remaining_frames = frames;
    p.target_angle = target;
    p.origin_x_fixed = static_cast<i32>(m_state.angle.vx) << 16;
    p.origin_y_fixed = static_cast<i32>(m_state.angle.vy) << 16;
    p.origin_z_fixed = static_cast<i32>(m_state.angle.vz) << 16;
    const i32 denom = static_cast<i32>(frames);
    p.step_x_fixed = DivSafe((static_cast<i32>(target.vx) - static_cast<i32>(m_state.angle.vx)) << 16, denom);
    p.step_y_fixed = DivSafe((static_cast<i32>(target.vy) - static_cast<i32>(m_state.angle.vy)) << 16, denom);
    p.step_z_fixed = DivSafe((static_cast<i32>(target.vz) - static_cast<i32>(m_state.angle.vz)) << 16, denom);
    m_state.refresh_count = frames;
}

void FieldCamera::BeginPanZoom(CameraAngle3 target, i16 target_offset_z, u8 frames) noexcept {
    BeginPanAngle(target, frames);
    m_state.pan.with_zoom = true;
    m_state.pan.target_offset_z = target_offset_z;
    m_state.pan.zoom_vel_fixed = DivSafe((static_cast<i32>(target_offset_z) - static_cast<i32>(m_state.offset_z)) << 16,
                                         static_cast<i32>(frames));
}

bool FieldCamera::OrbitByInput(bool view_held, bool up, bool down, bool left, bool right) noexcept {
    if (!view_held) {
        if (m_state.angle.vz >= kCameraAngle45 + 1) {
            m_state.ease_yaw_dir = 0u;
        } else if (m_state.angle.vz < kCameraAngle45) {
            m_state.ease_yaw_dir = 1u;
        }
        return true;
    }
    if (down && m_state.angle.vx >= kCameraOrbitPitchMin + 1) {
        m_state.angle.vx = static_cast<i16>(m_state.angle.vx - kCameraOrbitStep);
        m_state.orbit_angle.vx = static_cast<i16>(m_state.orbit_angle.vx - kCameraOrbitStep);
    }
    if (up && m_state.angle.vx < kCameraOrbitPitchMax) {
        m_state.angle.vx = static_cast<i16>(m_state.angle.vx + kCameraOrbitStep);
        m_state.orbit_angle.vx = static_cast<i16>(m_state.orbit_angle.vx + kCameraOrbitStep);
    }
    if (right && m_state.angle.vz < kCameraOrbitYawMax) {
        m_state.angle.vz = static_cast<i16>(m_state.angle.vz + kCameraOrbitStep);
        m_state.orbit_angle.vz = static_cast<i16>(m_state.orbit_angle.vz + kCameraOrbitStep);
    }
    if (left && m_state.angle.vz >= kCameraOrbitYawMin) {
        m_state.angle.vz = static_cast<i16>(m_state.angle.vz - kCameraOrbitStep);
        m_state.orbit_angle.vz = static_cast<i16>(m_state.orbit_angle.vz - kCameraOrbitStep);
    }
    return false;
}

bool FieldCamera::EaseToRest() noexcept {
    if (m_state.angle.vx >= kCameraOrbitPitchMin + 1) {
        m_state.angle.vx = static_cast<i16>(m_state.angle.vx - kCameraOrbitStep);
        m_state.orbit_angle.vx = static_cast<i16>(m_state.orbit_angle.vx - kCameraOrbitStep);
    } else {
        m_state.angle.vx = kCameraRestPitch;
        m_state.orbit_angle.vx = kCameraRestPitch;
    }

    if (m_state.angle.vz != kCameraAngle45) {
        if (m_state.ease_yaw_dir == 0u) {
            if (m_state.angle.vz >= kCameraAngle45 + 1) {
                m_state.angle.vz = static_cast<i16>(m_state.angle.vz - kCameraOrbitStep);
                m_state.orbit_angle.vz = static_cast<i16>(m_state.orbit_angle.vz - kCameraOrbitStep);
                return false;
            }
        } else if (m_state.angle.vz < kCameraAngle45) {
            m_state.angle.vz = static_cast<i16>(m_state.angle.vz + kCameraOrbitStep);
            m_state.orbit_angle.vz = static_cast<i16>(m_state.orbit_angle.vz + kCameraOrbitStep);
            return false;
        }
        m_state.angle.vz = kCameraAngle45;
        m_state.orbit_angle.vz = kCameraAngle45;
    }

    return m_state.angle.vx == kCameraRestPitch && m_state.angle.vz == kCameraRestYaw;
}

void FieldCamera::TriggerShake(i16 amplitude, u16 frames) noexcept {
    m_state.shake.amplitude = amplitude;
    m_state.shake.remaining_frames = frames;
    m_state.shake.phase = 0u;
    if (frames == 0u || amplitude == 0) {
        m_state.shake.offset_x = 0;
        m_state.shake.offset_y = 0;
        m_state.shake.offset_z = 0;
    }
}

WidescreenProjection FieldCamera::ComputeWidescreenProjection(u32 viewport_width, u32 viewport_height) const noexcept {
    const u32 w = viewport_width > 0u ? viewport_width : static_cast<u32>(kCameraClassicWidth);
    const u32 h = viewport_height > 0u ? viewport_height : static_cast<u32>(kCameraVirtualHeight);
    const f64 aspect = static_cast<f64>(w) / static_cast<f64>(h);
    const f64 classic_aspect = static_cast<f64>(kCameraClassicWidth) / static_cast<f64>(kCameraVirtualHeight);
    const f64 virtual_h = static_cast<f64>(kCameraVirtualHeight);
    const f64 virtual_w = virtual_h * aspect;
    const f64 fov_scale = std::max(1.0, aspect / classic_aspect);
    const i32 extra_cells =
        fov_scale > 1.0 ? static_cast<i32>(std::ceil((virtual_w - static_cast<f64>(kCameraClassicWidth)) / 32.0)) : 0;

    const auto rot = BuildRotationMatrix(m_state.angle);
    const f64 vx = static_cast<f64>(static_cast<i16>(static_cast<u32>(m_state.cam_x) >> 1u));
    const f64 vy = static_cast<f64>(static_cast<i16>(static_cast<u32>(m_state.cam_y) >> 1u));
    const f64 vz = static_cast<f64>(static_cast<i16>(static_cast<u32>(m_state.height) >> 1u));
    const std::array<f64, 3u> trans{{
        rot[0u][0u] * vx + rot[0u][1u] * vy + rot[0u][2u] * vz +
            static_cast<f64>(m_state.offset_x + m_state.shake.offset_x),
        rot[1u][0u] * vx + rot[1u][1u] * vy + rot[1u][2u] * vz +
            static_cast<f64>(m_state.offset_y + m_state.shake.offset_y),
        rot[2u][0u] * vx + rot[2u][1u] * vy + rot[2u][2u] * vz +
            static_cast<f64>(m_state.offset_z + m_state.shake.offset_z + kCameraBaseDepthZ),
    }};

    return WidescreenProjection{
        .viewport_width = w,
        .viewport_height = h,
        .aspect_ratio = aspect,
        .virtual_width = virtual_w,
        .virtual_height = virtual_h,
        .horizontal_fov_scale = fov_scale,
        .extra_cull_cells_x = extra_cells,
        .rotation_matrix = rot,
        .translation = trans,
    };
}

void FieldCamera::TickPan(bool& out_finished) noexcept {
    auto& p = m_state.pan;
    if (!p.active) return;

    if (p.remaining_frames != 0u) {
        p.origin_x_fixed += p.step_x_fixed;
        p.origin_y_fixed += p.step_y_fixed;
        p.origin_z_fixed += p.step_z_fixed;
        m_state.angle.vx = static_cast<i16>(p.origin_x_fixed >> 16);
        m_state.angle.vy = static_cast<i16>(p.origin_y_fixed >> 16);
        m_state.angle.vz = static_cast<i16>(p.origin_z_fixed >> 16);
        --p.remaining_frames;

        if (p.with_zoom) {
            const i32 next_z = (static_cast<i32>(m_state.offset_z) << 16) + p.zoom_vel_fixed;
            m_state.offset_z = static_cast<i16>(next_z >> 16);
            if (p.zoom_vel_fixed < 0) {
                if (m_state.offset_z < p.target_offset_z) m_state.offset_z = p.target_offset_z;
            } else if (m_state.offset_z > p.target_offset_z) {
                m_state.offset_z = p.target_offset_z;
            }
        }
        m_state.refresh_count = 2u;
        return;
    }

    m_state.angle = p.target_angle;
    if (p.with_zoom) m_state.offset_z = p.target_offset_z;
    p.active = false;
    m_state.refresh_count = 2u;
    out_finished = true;
}

void FieldCamera::TickShake() noexcept {
    auto& s = m_state.shake;
    if (s.remaining_frames == 0u) {
        s.offset_x = 0;
        s.offset_y = 0;
        s.offset_z = 0;
        return;
    }
    static constexpr std::array<i8, 4u> kShakePatternX{{1, -1, 1, -1}};
    static constexpr std::array<i8, 4u> kShakePatternY{{0, 1, -1, 0}};
    const usize idx = s.phase & 3u;
    s.offset_x = static_cast<i16>(s.amplitude * kShakePatternX[idx]);
    s.offset_y = static_cast<i16>((s.amplitude / 2) * kShakePatternY[idx]);
    s.offset_z = 0;
    ++s.phase;
    --s.remaining_frames;
    if (s.remaining_frames == 0u) {
        s.offset_x = 0;
        s.offset_y = 0;
        s.offset_z = 0;
    }
}

} // namespace bof3::sim_field
