#pragma once

// Pure headless C++23 Field Camera Controller implementing exact BOF3
// isometric scroll/follow, tile-ring wrap, angle turn/pan/zoom, pad orbit/ease,
// screen shake, and widescreen projection math with zero GPU/window headers.

#include <bof3/sim/field/field_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>

namespace bof3::sim_field {

inline constexpr i16 kCameraAngleCircle = 4096;
inline constexpr i16 kCameraAngleMask = 0x0FFF;
inline constexpr i16 kCameraAngle45 = 512;
inline constexpr i16 kCameraRestPitch = -682;
inline constexpr i16 kCameraRestYaw = kCameraAngle45;
inline constexpr i16 kCameraOrbitStep = 22;
inline constexpr i16 kCameraOrbitPitchMin = -682;
inline constexpr i16 kCameraOrbitPitchMax = -455;
inline constexpr i16 kCameraOrbitYawMin = 171;
inline constexpr i16 kCameraOrbitYawMax = 853;
inline constexpr i32 kCameraTileWrapThreshold = 0x200;
inline constexpr i32 kCameraBaseDepthZ = 0x1194;
inline constexpr i32 kCameraVirtualHeight = 240;
inline constexpr i32 kCameraClassicWidth = 320;

struct CameraAngle3 {
    i16 vx = kCameraRestPitch;
    i16 vy = 0;
    i16 vz = kCameraRestYaw;

    [[nodiscard]] bool operator==(const CameraAngle3&) const noexcept = default;
};

struct CameraShakeState {
    i16 offset_x = 0;
    i16 offset_y = 0;
    i16 offset_z = 0;
    i16 amplitude = 0;
    u16 remaining_frames = 0u;
    u32 phase = 0u;
};

struct CameraPanState {
    bool active = false;
    bool with_zoom = false;
    u8 remaining_frames = 0u;
    i32 origin_x_fixed = 0;
    i32 origin_y_fixed = 0;
    i32 origin_z_fixed = 0;
    i32 step_x_fixed = 0;
    i32 step_y_fixed = 0;
    i32 step_z_fixed = 0;
    CameraAngle3 target_angle{};
    i16 target_offset_z = 0;
    i32 zoom_vel_fixed = 0;
};

struct CameraStepResult {
    bool moving = false;
    bool col_next_refill = false;
    bool col_prev_refill = false;
    bool row_next_refill = false;
    bool row_prev_refill = false;
    bool angle_changed = false;
    bool pan_finished = false;
    i32 translation_x = 0;
    i32 translation_y = 0;
    i32 translation_z = kCameraBaseDepthZ;
};

struct WidescreenProjection {
    u32 viewport_width = 320u;
    u32 viewport_height = 240u;
    f64 aspect_ratio = 4.0 / 3.0;
    f64 virtual_width = 320.0;
    f64 virtual_height = 240.0;
    f64 horizontal_fov_scale = 1.0;
    i32 extra_cull_cells_x = 0;
    std::array<std::array<f64, 3u>, 3u> rotation_matrix{};
    std::array<f64, 3u> translation{};
};

struct FieldCameraState {
    CameraAngle3 angle{};
    CameraAngle3 previous_angle{};
    CameraAngle3 bias{};
    CameraAngle3 orbit_angle{};
    i32 scroll_x_fixed = 0;
    i32 scroll_y_fixed = 0;
    i32 cam_x = 0;
    i32 cam_y = 0;
    i32 height = 0;
    i16 offset_x = 0;
    i16 offset_y = 0;
    i16 offset_z = 0;
    i16 speed = 32;
    i16 height_delta = 0;
    i16 tile_rem_x = 0;
    i16 tile_rem_y = 0;
    bool moving = false;
    u8 refresh_count = 0u;
    u8 ease_yaw_dir = 0u;
    CameraPanState pan{};
    CameraShakeState shake{};
};

// Converts degrees to 4096-unit PS1 angle space matching bof3-decomp DEG(d).
[[nodiscard]] constexpr i16 DegreesToAngleUnits(i16 degrees) noexcept {
    return static_cast<i16>((static_cast<i32>(degrees) * kCameraAngleCircle) / 360);
}

class FieldCamera {
public:
    FieldCamera() = default;

    void Reset(i32 scroll_x_fixed, i32 scroll_y_fixed, i16 ground_height) noexcept;

    [[nodiscard]] FieldCameraState& State() noexcept { return m_state; }
    [[nodiscard]] const FieldCameraState& State() const noexcept { return m_state; }

    // Exact Area_ScrollUpdateWalk parity.
    void ConfigureWalkScroll(i32 actor_x_fixed, i32 actor_y_fixed, i32 vel_x, i32 vel_y, i32 vel_z, u8 timer, u8 facing,
                             u8 speed_index) noexcept;

    // Exact Area_ScrollAdvance parity.
    void AdvanceScrollHeight(i16 new_height, bool map_scroll_flag_nonzero = false) noexcept;

    // Exact Camera_Update scroll/wrap/refresh parity plus active pan/zoom and shake ticks.
    [[nodiscard]] CameraStepResult Step(bool map_scroll_flag_nonzero = false) noexcept;

    // Exact Camera_StepX/Y/Z and Camera_TurnX/Y/Z parity.
    [[nodiscard]] u8 StepX(i16 target, i8 step) noexcept;
    [[nodiscard]] u8 StepY(i16 target, i8 step) noexcept;
    [[nodiscard]] u8 StepZ(i16 target, i8 step) noexcept;
    [[nodiscard]] u8 TurnX(i16 target_degrees, i8 step_degrees) noexcept;
    [[nodiscard]] u8 TurnY(i16 target_degrees, i8 step_degrees) noexcept;
    [[nodiscard]] u8 TurnZ(i16 target_degrees, i8 step_degrees) noexcept;

    // Exact Camera_PanAngle* and Camera_PanZoom* parity.
    void BeginPanAngle(CameraAngle3 target, u8 frames) noexcept;
    void BeginPanZoom(CameraAngle3 target, i16 target_offset_z, u8 frames) noexcept;

    // Exact Game_CameraOrbitByPad and Game_EaseCameraToRest parity.
    // OrbitByInput returns true when view is released and ease-back should begin.
    [[nodiscard]] bool OrbitByInput(bool view_held, bool up, bool down, bool left, bool right) noexcept;
    [[nodiscard]] bool EaseToRest() noexcept;

    // Deterministic screen shake impulse.
    void TriggerShake(i16 amplitude, u16 frames) noexcept;

    // Pure headless widescreen projection & culling metadata (zero GPU dependency).
    [[nodiscard]] WidescreenProjection ComputeWidescreenProjection(u32 viewport_width,
                                                                   u32 viewport_height) const noexcept;

private:
    void TickPan(bool& out_finished) noexcept;
    void TickShake() noexcept;

    FieldCameraState m_state{};
};

} // namespace bof3::sim_field
