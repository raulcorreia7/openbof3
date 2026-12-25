#pragma once

// Deterministic trauma-squared camera shake with gradient noise offsets,
// directional spring-damper hit-recoil impulses, and accessibility scaling.
// Zero heap allocations in all code paths.

#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>

namespace client {

using core::f32;
using core::u32;
using core::Vec3;

inline constexpr f32 kDefaultTraumaDecayPerSec = 1.6f;
inline constexpr f32 kDefaultShakeNoiseFreqHz = 18.0f;
inline constexpr f32 kDefaultShakeMaxOffsetXY = 0.35f;
inline constexpr f32 kDefaultShakeMaxOffsetZ = 0.15f;
inline constexpr f32 kDefaultShakeMaxPitchYawRad = 0.03f;
inline constexpr f32 kDefaultShakeMaxRollRad = 0.06f;
inline constexpr f32 kDefaultRecoilStiffness = 180.0f;
inline constexpr f32 kDefaultRecoilDamping = 18.0f;
inline constexpr u32 kDefaultShakeSeed = 0x51A7E202u;

struct CameraShakeConfig {
    f32 trauma_decay_per_sec = kDefaultTraumaDecayPerSec;
    f32 noise_frequency_hz = kDefaultShakeNoiseFreqHz;
    f32 max_offset_x = kDefaultShakeMaxOffsetXY;
    f32 max_offset_y = kDefaultShakeMaxOffsetXY;
    f32 max_offset_z = kDefaultShakeMaxOffsetZ;
    f32 max_pitch_rad = kDefaultShakeMaxPitchYawRad;
    f32 max_yaw_rad = kDefaultShakeMaxPitchYawRad;
    f32 max_roll_rad = kDefaultShakeMaxRollRad;
    f32 recoil_stiffness = kDefaultRecoilStiffness;
    f32 recoil_damping = kDefaultRecoilDamping;
    u32 seed = kDefaultShakeSeed;
};

struct CameraShakeOutput {
    Vec3 translation{0.0f};
    Vec3 rotation_euler_rad{0.0f};
    f32 effective_shake = 0.0f;
};

class CameraShake {
public:
    CameraShake() noexcept = default;
    explicit CameraShake(const CameraShakeConfig& config) noexcept;

    void SetConfig(const CameraShakeConfig& config) noexcept;
    [[nodiscard]] const CameraShakeConfig& Config() const noexcept { return m_config; }

    // Accessibility multiplier clamped strictly to [0, 1].
    void SetScreenShakeScale(f32 scale) noexcept;
    [[nodiscard]] f32 ScreenShakeScale() const noexcept { return m_screen_shake_scale; }

    void AddTrauma(f32 amount) noexcept;
    void SetTrauma(f32 value) noexcept;
    [[nodiscard]] f32 Trauma() const noexcept { return m_trauma; }

    void AddRecoilImpulse(const Vec3& direction, f32 magnitude) noexcept;

    void Update(f32 dt) noexcept;
    [[nodiscard]] CameraShakeOutput Sample() const noexcept { return m_output; }
    void Reset() noexcept;

private:
    void RecomputeSample() noexcept;

    CameraShakeConfig m_config{};
    CameraShakeOutput m_output{};
    Vec3 m_recoil_offset{0.0f};
    Vec3 m_recoil_velocity{0.0f};
    f32 m_screen_shake_scale = 1.0f;
    f32 m_trauma = 0.0f;
    f32 m_time_sec = 0.0f;
};

} // namespace client
