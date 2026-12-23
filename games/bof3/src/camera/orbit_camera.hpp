#pragma once

#include <bof3/types.hpp>
#include <engine/base/math.hpp>
#include <openbof/contract.hpp>

namespace bof3 {

using namespace core;

enum class CameraPreset : u8 {
    Standard = 0,
    Close,
    Wide,
    Overhead,
};

struct CameraBasis {
    Vec2 right{1.0f, 0.0f};
    Vec2 forward{0.0f, -1.0f};
};

// Isometric orbital field camera with discrete 90-degree yaw steps, smooth angular easing,
// pitch/zoom presets, cut-epoch snapping on area transitions, and Hor+ widescreen export.
class OrbitCamera {
public:
    static constexpr i32 kDefaultYawDeg = 45;
    static constexpr i32 kYawStepDeg = 90;
    static constexpr i32 kFullCircleDeg = 360;
    static constexpr f32 kTileWorldUnits = 128.0f;
    static constexpr f32 kVirtualScreenHeightPx = 240.0f;
    static constexpr f32 kRetailBaseZ = 4500.0f;
    static constexpr f32 kRetailGeomScreen = 1000.0f;
    static constexpr f32 kRetailNearZ = 64.0f;
    static constexpr f32 kRetailFarZ = 32768.0f;
    static constexpr f32 kRetailPitchRad = -math::kPi / 6.0f;
    static constexpr f32 kRetailDistanceTiles = kRetailBaseZ / kTileWorldUnits;
    static constexpr f32 kRetailFocalLength = (2.0f * kRetailGeomScreen) / kVirtualScreenHeightPx;
    static constexpr f32 kRetailNearPlane = kRetailNearZ / kTileWorldUnits;
    static constexpr f32 kRetailFarPlane = kRetailFarZ / kTileWorldUnits;
    static constexpr f32 kDefaultFocalLength = kRetailFocalLength;
    static constexpr f32 kDefaultNearPlane = kRetailNearPlane;
    static constexpr f32 kDefaultFarPlane = kRetailFarPlane;

    OrbitCamera() noexcept;

    void Reset(i32 yaw_deg, Vec3 target) noexcept;
    void SnapCut(Vec3 target) noexcept;
    void SetPreset(CameraPreset preset, bool snap = false) noexcept;
    void SetYawDegrees(i32 yaw_deg, bool snap = false) noexcept;
    void StepNext() noexcept;
    void StepPrevious() noexcept;
    void Update(f64 dt, u32 pressed_mask, Vec3 desired_target) noexcept;

    [[nodiscard]] i32 TargetYawDegrees() const noexcept { return m_target_yaw_deg; }
    [[nodiscard]] f32 CurrentYawDegrees() const noexcept { return m_current_yaw_deg; }
    [[nodiscard]] f32 PitchRadians() const noexcept { return m_current_pitch_rad; }
    [[nodiscard]] f32 Distance() const noexcept { return m_current_distance; }
    [[nodiscard]] f32 FocalLength() const noexcept { return m_focal_length; }
    [[nodiscard]] Vec3 Target() const noexcept { return m_current_target; }
    [[nodiscard]] u64 CutEpoch() const noexcept { return m_cut_epoch; }
    [[nodiscard]] CameraPreset Preset() const noexcept { return m_preset; }
    [[nodiscard]] CameraBasis Basis() const noexcept;
    [[nodiscard]] Vec3 EyePosition() const noexcept;
    [[nodiscard]] openbof::CameraView ToCameraView(bool allow_widescreen = true) const noexcept;

private:
    static constexpr f32 kDefaultPitchRad = kRetailPitchRad;
    static constexpr f32 kDefaultDistance = kRetailDistanceTiles;

    CameraPreset m_preset = CameraPreset::Standard;
    i32 m_target_yaw_deg = kDefaultYawDeg;
    f32 m_current_yaw_deg = static_cast<f32>(kDefaultYawDeg);
    f32 m_target_pitch_rad = kDefaultPitchRad;
    f32 m_current_pitch_rad = kDefaultPitchRad;
    f32 m_target_distance = kDefaultDistance;
    f32 m_current_distance = kDefaultDistance;
    f32 m_focal_length = kDefaultFocalLength;
    Vec3 m_current_target{0.0f};
    u64 m_cut_epoch = 0u;
};

} // namespace bof3
