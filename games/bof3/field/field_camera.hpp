#pragma once

#include <bof3/types.hpp>
#include <engine/core/math.hpp>
#include <openbof/contract.hpp>

#include <vector>

namespace bof3::field {

using namespace core;

// Retail PS1 constants from decomp include/sys/scene.h and game_clock.c.
inline constexpr i16 kAreaCameraStep = 22;
inline constexpr i16 kAreaCameraRestPitch = -682; // -0x2AA
inline constexpr i16 kAreaCameraMinPitch = -681;  // -0x2A9
inline constexpr i16 kAreaCameraMaxPitch = -455;  // -0x1C7
inline constexpr i16 kAreaCameraRestYaw = 512;    // ANGLE_45 (4096 = 360 deg)
inline constexpr i16 kAreaCameraMinYaw = 171;
inline constexpr i16 kAreaCameraMaxYaw = 853;
inline constexpr f32 kPsxAngleToRad = math::kTwoPi / 4096.0f;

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

    void Reset(Vec3 target, i16 yaw = kAreaCameraRestYaw, i16 pitch = kAreaCameraRestPitch) noexcept;
    void SnapCut(Vec3 target) noexcept;

    void SetZones(std::vector<CameraZone> zones);
    void ClearZones() noexcept { m_zones.clear(); }

    // Advances retail AREA_CAMERA_STEP = 22 pad orbit, rest easing, and zone rails.
    void Tick(const CameraInput& input, Vec3 focus_target) noexcept;

    [[nodiscard]] i16 PitchPsx() const noexcept { return m_pitch_psx; }
    [[nodiscard]] i16 YawPsx() const noexcept { return m_yaw_psx; }
    [[nodiscard]] f32 PitchRadians() const noexcept { return static_cast<f32>(m_pitch_psx) * kPsxAngleToRad; }
    [[nodiscard]] f32 YawRadians() const noexcept { return static_cast<f32>(m_yaw_psx) * kPsxAngleToRad; }
    [[nodiscard]] Vec3 Target() const noexcept { return m_target; }
    [[nodiscard]] f32 Distance() const noexcept { return m_distance; }
    [[nodiscard]] u64 CutEpoch() const noexcept { return m_cut_epoch; }
    [[nodiscard]] Vec3 EyePosition() const noexcept;
    [[nodiscard]] openbof::CameraView ToCameraView(bool allow_widescreen = true,
                                                   const BattleSwirlTransition* swirl = nullptr) const noexcept;

private:
    void OrbitByPad(const CameraInput& input) noexcept;
    void EaseToRest(i16 rest_pitch, i16 rest_yaw) noexcept;

    Vec3 m_target{0.0f};
    i16 m_pitch_psx = kAreaCameraRestPitch;
    i16 m_yaw_psx = kAreaCameraRestYaw;
    i16 m_rest_yaw_psx = kAreaCameraRestYaw;
    bool m_ease_yaw_positive = false;
    f32 m_distance = kRetailDistanceTiles;
    u64 m_cut_epoch = 0u;
    std::vector<CameraZone> m_zones{};
};

} // namespace bof3::field
