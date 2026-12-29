#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/precision.hpp>
#include <engine/core/math/scalar.hpp>
#include <engine/core/math/vector.hpp>

#include <numbers>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3::field {

using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::Vec2;
using ::core::Vec3;
// PS1 fixed-point field camera pitch/yaw limits (4096 units = 360 deg).
inline constexpr i16 kAreaCameraStep = 22;
inline constexpr i16 kAreaCameraRestPitch = -682; // -0x2AA
inline constexpr i16 kAreaCameraMinPitch = -681;  // -0x2A9
inline constexpr i16 kAreaCameraMaxPitch = -455;  // -0x1C7
inline constexpr i16 kAreaCameraRestYaw = 512;    // ANGLE_45 (4096 = 360 deg)
inline constexpr i16 kAreaCameraMinYaw = 171;
inline constexpr i16 kAreaCameraMaxYaw = 853;
inline constexpr f32 kPsxAngleToRad = math::kTwoPi / 4096.0f;
inline constexpr f64 kPsxAngleToRadF64 = (2.0 * std::numbers::pi_v<f64>) / 4096.0;

struct CameraZone {
    Vec2 min_xz{0.0f, 0.0f};
    Vec2 max_xz{0.0f, 0.0f};
    i16 target_pitch = kAreaCameraRestPitch;
    i16 target_yaw = kAreaCameraRestYaw;
    f32 target_distance = 35.15625f; // 4500 / 128 tiles
    bool lock_orbit = false;
};

struct CameraInput {
    bool view_held = false;
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool snap_left_90 = false;
    bool snap_right_90 = false;
    f32 analog_yaw = 0.0f;   // [-1, 1] continuous yaw orbit (ModernContinuous)
    f32 analog_pitch = 0.0f; // [-1, 1] continuous pitch orbit (ModernContinuous)
};

enum class SwirlPhase : u8 {
    Idle = 0,
    Flash,
    Swirl,
    Hold,
    Complete,
};

// Deterministic battle-entry swirl transition state machine.
class BattleSwirlTransition {
public:
    static constexpr u32 kFlashFrames = 6u;
    static constexpr u32 kSwirlFrames = 24u;
    static constexpr u32 kHoldFrames = 4u;
    static constexpr f32 kMaxSwirlSpinRad = math::kTwoPi * 2.0f;
    static constexpr f32 kMaxSwirlZoom = 2.4f;

    void Start() noexcept;
    void Reset() noexcept;
    void Tick() noexcept;

    [[nodiscard]] bool Active() const noexcept {
        return m_phase != SwirlPhase::Idle && m_phase != SwirlPhase::Complete;
    }
    [[nodiscard]] bool Finished() const noexcept { return m_phase == SwirlPhase::Complete; }
    [[nodiscard]] SwirlPhase Phase() const noexcept { return m_phase; }
    [[nodiscard]] f32 Progress() const noexcept;
    [[nodiscard]] f32 SpinRadians() const noexcept;
    [[nodiscard]] f32 ZoomScale() const noexcept;
    [[nodiscard]] f32 FlashAlpha() const noexcept;

private:
    SwirlPhase m_phase = SwirlPhase::Idle;
    u32 m_frame = 0u;
};

// Retail AREA_CAMERA_STEP = 22 rail/zone field camera.
class FieldCamera {
public:
    static constexpr f32 kRetailBaseZ = 4500.0f;
    static constexpr f32 kRetailTileUnits = 128.0f;
    static constexpr f32 kRetailDistanceTiles = kRetailBaseZ / kRetailTileUnits;
    static constexpr f32 kRetailGeomScreen = 1000.0f;
    static constexpr f32 kVirtualScreenHeightPx = 240.0f;
    static constexpr f32 kRetailFocalLength = (2.0f * kRetailGeomScreen) / kVirtualScreenHeightPx;
    static constexpr f32 kRetailNearPlane = 64.0f / kRetailTileUnits;
    static constexpr f32 kRetailFarPlane = 32768.0f / kRetailTileUnits;
    static constexpr i16 kPsxQuarterTurn = 1024;
    static constexpr i16 kPsxAngleMask = 4095;

    void SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept;
    [[nodiscard]] bof3::core::PrecisionPolicy Precision() const noexcept { return m_precision; }

    void Reset(Vec3 target, i16 yaw = kAreaCameraRestYaw, i16 pitch = kAreaCameraRestPitch) noexcept;
    void ResetPrecise(DVec3 target, f64 yaw_rad, f64 pitch_rad) noexcept;
    void SnapCut(Vec3 target) noexcept;
    void SnapCutPrecise(DVec3 target) noexcept;

    void SetZones(std::vector<CameraZone> zones);
    void ClearZones() noexcept { m_zones.clear(); }

    // Advances retail AREA_CAMERA_STEP = 22 pad orbit (RetailParity) or smooth continuous orbit (ModernContinuous).
    void Tick(const CameraInput& input, Vec3 focus_target) noexcept;
    void TickPrecise(const CameraInput& input, DVec3 focus_target) noexcept;

    [[nodiscard]] i16 PitchPsx() const noexcept { return m_pitch_psx; }
    [[nodiscard]] i16 YawPsx() const noexcept { return m_yaw_psx; }
    [[nodiscard]] f32 PitchRadians() const noexcept {
        return m_precision.IsModernContinuous() ? static_cast<f32>(m_pitch_rad)
                                                : static_cast<f32>(m_pitch_psx) * kPsxAngleToRad;
    }
    [[nodiscard]] f32 YawRadians() const noexcept {
        return m_precision.IsModernContinuous() ? static_cast<f32>(m_yaw_rad)
                                                : static_cast<f32>(m_yaw_psx) * kPsxAngleToRad;
    }
    [[nodiscard]] f64 PitchRadiansF64() const noexcept { return m_pitch_rad; }
    [[nodiscard]] f64 YawRadiansF64() const noexcept { return m_yaw_rad; }
    [[nodiscard]] Vec3 Target() const noexcept { return m_target; }
    [[nodiscard]] DVec3 TargetPrecise() const noexcept { return m_target_precise; }
    [[nodiscard]] f32 Distance() const noexcept { return m_distance; }
    [[nodiscard]] u64 CutEpoch() const noexcept { return m_cut_epoch; }
    [[nodiscard]] Vec3 EyePosition() const noexcept;
    [[nodiscard]] DVec3 EyePositionPrecise() const noexcept;
    [[nodiscard]] sdk::CameraView ToCameraView(bool allow_widescreen = true,
                                               const BattleSwirlTransition* swirl = nullptr) const noexcept;

private:
    void OrbitByPad(const CameraInput& input) noexcept;
    void EaseToRest(i16 rest_pitch, i16 rest_yaw) noexcept;
    void OrbitContinuous(const CameraInput& input) noexcept;
    void EaseContinuousToRest(f64 rest_pitch_rad, f64 rest_yaw_rad) noexcept;

    bof3::core::PrecisionPolicy m_precision{bof3::core::QuantizationMode::RetailParity};
    Vec3 m_target{0.0f};
    DVec3 m_target_precise{0.0};
    i16 m_pitch_psx = kAreaCameraRestPitch;
    i16 m_yaw_psx = kAreaCameraRestYaw;
    i16 m_rest_yaw_psx = kAreaCameraRestYaw;
    f64 m_pitch_rad = static_cast<f64>(kAreaCameraRestPitch) * kPsxAngleToRadF64;
    f64 m_yaw_rad = static_cast<f64>(kAreaCameraRestYaw) * kPsxAngleToRadF64;
    f64 m_rest_yaw_rad = static_cast<f64>(kAreaCameraRestYaw) * kPsxAngleToRadF64;
    bool m_ease_yaw_positive = false;
    f32 m_distance = kRetailDistanceTiles;
    u64 m_cut_epoch = 0u;
    std::vector<CameraZone> m_zones{};
};

} // namespace bof3::field
