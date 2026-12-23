#include <engine/client/camera_shake.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr u32 kHashMul1 = 0x27D4EB2Du;
constexpr u32 kHashMul2 = 0x165667B1u;
constexpr u32 kHashShift15 = 15u;
constexpr u32 kHashShift13 = 13u;
constexpr u32 kHashShift16 = 16u;
constexpr u32 kHashMantissaMask = 0x00FFFFFFu;
constexpr f32 kHashInvRange = 1.0f / static_cast<f32>(0x00FFFFFFu);
constexpr f32 kSmoothstepA = 3.0f;
constexpr f32 kSmoothstepB = 2.0f;
constexpr f32 kChannelStride = 17.3f;
constexpr f32 kMinMaxSubstep = 1.0f / 60.0f;
constexpr u32 kChannelPitch = 0u;
constexpr u32 kChannelYaw = 1u;
constexpr u32 kChannelRoll = 2u;
constexpr u32 kChannelPosX = 3u;
constexpr u32 kChannelPosY = 4u;
constexpr u32 kChannelPosZ = 5u;

[[nodiscard]] f32 HashLattice(i32 x, u32 seed) noexcept {
    u32 h = static_cast<u32>(x) * kHashMul1 ^ seed * kHashMul2;
    h ^= h >> kHashShift15;
    h *= kHashMul1;
    h ^= h >> kHashShift13;
    h *= kHashMul2;
    h ^= h >> kHashShift16;
    const f32 unit = static_cast<f32>(h & kHashMantissaMask) * kHashInvRange;
    return unit * 2.0f - 1.0f;
}

[[nodiscard]] f32 Smoothstep01(f32 t) noexcept {
    return t * t * (kSmoothstepA - kSmoothstepB * t);
}

// Deterministic 1D value-gradient noise for smooth, repeatable camera shake channels.
[[nodiscard]] f32 SampleNoise1D(f32 x, u32 channel, u32 seed) noexcept {
    const f32 shifted = x + static_cast<f32>(channel) * kChannelStride;
    const f32 base = std::floor(shifted);
    const auto i0 = static_cast<i32>(base);
    const f32 f = shifted - base;
    const f32 u = Smoothstep01(f);
    const u32 ch_seed = seed ^ (channel * kHashMul1);
    const f32 g0 = HashLattice(i0, ch_seed);
    const f32 g1 = HashLattice(i0 + 1, ch_seed);
    return g0 + (g1 - g0) * u;
}

} // namespace

CameraShake::CameraShake(const CameraShakeConfig& config) noexcept : m_config(config) {}

void CameraShake::SetConfig(const CameraShakeConfig& config) noexcept {
    m_config = config;
    RecomputeSample();
}

void CameraShake::SetScreenShakeScale(f32 scale) noexcept {
    if (!std::isfinite(scale)) {
        m_screen_shake_scale = 0.0f;
    } else {
        m_screen_shake_scale = std::clamp(scale, 0.0f, 1.0f);
    }
    RecomputeSample();
}

void CameraShake::AddTrauma(f32 amount) noexcept {
    if (!std::isfinite(amount) || amount <= 0.0f) return;
    m_trauma = std::clamp(m_trauma + amount, 0.0f, 1.0f);
    RecomputeSample();
}

void CameraShake::SetTrauma(f32 value) noexcept {
    if (!std::isfinite(value)) {
        m_trauma = 0.0f;
    } else {
        m_trauma = std::clamp(value, 0.0f, 1.0f);
    }
    RecomputeSample();
}

void CameraShake::AddRecoilImpulse(const Vec3& direction, f32 magnitude) noexcept {
    if (!std::isfinite(magnitude) || magnitude <= 0.0f) return;
    const Vec3 dir = math::SafeNormalize(direction, Vec3{0.0f});
    m_recoil_velocity += dir * magnitude;
}

void CameraShake::Update(f32 dt) noexcept {
    if (!std::isfinite(dt) || dt <= 0.0f) return;
    m_time_sec += dt;
    m_trauma = std::max(0.0f, m_trauma - std::max(0.0f, m_config.trauma_decay_per_sec) * dt);

    // Substep spring-damper recoil for stability across large dt values.
    f32 remaining = dt;
    while (remaining > 0.0f) {
        const f32 step = std::min(remaining, kMinMaxSubstep);
        const Vec3 accel = -m_recoil_offset * std::max(0.0f, m_config.recoil_stiffness) -
                           m_recoil_velocity * std::max(0.0f, m_config.recoil_damping);
        m_recoil_velocity += accel * step;
        m_recoil_offset += m_recoil_velocity * step;
        remaining -= step;
    }
    RecomputeSample();
}

void CameraShake::Reset() noexcept {
    m_trauma = 0.0f;
    m_time_sec = 0.0f;
    m_recoil_offset = Vec3{0.0f};
    m_recoil_velocity = Vec3{0.0f};
    m_output = CameraShakeOutput{};
}

void CameraShake::RecomputeSample() noexcept {
    const f32 shake = m_trauma * m_trauma * m_screen_shake_scale;
    const f32 phase = m_time_sec * std::max(0.0f, m_config.noise_frequency_hz);
    const Vec3 noise_pos{
        SampleNoise1D(phase, kChannelPosX, m_config.seed) * m_config.max_offset_x,
        SampleNoise1D(phase, kChannelPosY, m_config.seed) * m_config.max_offset_y,
        SampleNoise1D(phase, kChannelPosZ, m_config.seed) * m_config.max_offset_z,
    };
    const Vec3 noise_rot{
        SampleNoise1D(phase, kChannelPitch, m_config.seed) * m_config.max_pitch_rad,
        SampleNoise1D(phase, kChannelYaw, m_config.seed) * m_config.max_yaw_rad,
        SampleNoise1D(phase, kChannelRoll, m_config.seed) * m_config.max_roll_rad,
    };
    m_output.translation = noise_pos * shake + m_recoil_offset * m_screen_shake_scale;
    m_output.rotation_euler_rad = noise_rot * shake;
    m_output.effective_shake = shake;
}

} // namespace client
