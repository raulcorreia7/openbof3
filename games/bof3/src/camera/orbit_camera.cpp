#include "camera/orbit_camera.hpp"

#include <algorithm>
#include <cmath>

namespace bof3 {
namespace {

constexpr f32 kDegToRad = math::kPi / 180.0f;
constexpr f32 kHalfCircleDeg = 180.0f;
constexpr f32 kFullCircleDegF = 360.0f;
constexpr f32 kYawEaseRate = 12.0f;
constexpr f32 kParamEaseRate = 10.0f;
constexpr f32 kTargetEaseRate = 14.0f;
constexpr f32 kAngleSnapEpsilonDeg = 0.05f;
constexpr f32 kClosePitchRad = -0.44f;
constexpr f32 kCloseDistanceTiles = 24.0f;
constexpr f32 kWidePitchRad = -0.56f;
constexpr f32 kWideDistanceTiles = 48.0f;
constexpr f32 kOverheadPitchRad = -1.05f;
constexpr f32 kOverheadDistanceTiles = 42.0f;

struct PresetParams {
    f32 pitch_rad;
    f32 distance;
    f32 focal_length;
};

[[nodiscard]] constexpr PresetParams ParamsForPreset(CameraPreset preset) noexcept {
    switch (preset) {
    case CameraPreset::Standard:
        return {OrbitCamera::kRetailPitchRad, OrbitCamera::kRetailDistanceTiles, OrbitCamera::kRetailFocalLength};
    case CameraPreset::Close:
        return {kClosePitchRad, kCloseDistanceTiles, OrbitCamera::kRetailFocalLength};
    case CameraPreset::Wide:
        return {kWidePitchRad, kWideDistanceTiles, OrbitCamera::kRetailFocalLength};
    case CameraPreset::Overhead:
        return {kOverheadPitchRad, kOverheadDistanceTiles, OrbitCamera::kRetailFocalLength};
    }
    return {OrbitCamera::kRetailPitchRad, OrbitCamera::kRetailDistanceTiles, OrbitCamera::kRetailFocalLength};
}

[[nodiscard]] constexpr i32 NormalizeYawInt(i32 deg) noexcept {
    i32 wrapped = deg % OrbitCamera::kFullCircleDeg;
    if (wrapped < 0) wrapped += OrbitCamera::kFullCircleDeg;
    return wrapped;
}

[[nodiscard]] f32 NormalizeYawFloat(f32 deg) noexcept {
    f32 wrapped = std::fmod(deg, kFullCircleDegF);
    if (wrapped < 0.0f) wrapped += kFullCircleDegF;
    return wrapped;
}

[[nodiscard]] f32 ShortestAngleDelta(f32 from_deg, f32 to_deg) noexcept {
    f32 delta = std::fmod(to_deg - from_deg, kFullCircleDegF);
    if (delta > kHalfCircleDeg) delta -= kFullCircleDegF;
    if (delta <= -kHalfCircleDeg) delta += kFullCircleDegF;
    return delta;
}

[[nodiscard]] f32 EaseFactor(f32 rate, f64 dt) noexcept {
    if (dt <= 0.0) return 0.0f;
    return 1.0f - std::exp(-rate * static_cast<f32>(dt));
}

} // namespace

OrbitCamera::OrbitCamera() noexcept {
    SetPreset(CameraPreset::Standard, true);
}

void OrbitCamera::Reset(i32 yaw_deg, Vec3 target) noexcept {
    m_target_yaw_deg = NormalizeYawInt(yaw_deg);
    m_current_yaw_deg = static_cast<f32>(m_target_yaw_deg);
    const PresetParams params = ParamsForPreset(m_preset);
    m_target_pitch_rad = params.pitch_rad;
    m_current_pitch_rad = params.pitch_rad;
    m_target_distance = params.distance;
    m_current_distance = params.distance;
    m_focal_length = params.focal_length;
    m_current_target = target;
    ++m_cut_epoch;
}

void OrbitCamera::SnapCut(Vec3 target) noexcept {
    m_current_yaw_deg = static_cast<f32>(m_target_yaw_deg);
    m_current_pitch_rad = m_target_pitch_rad;
    m_current_distance = m_target_distance;
    m_current_target = target;
    ++m_cut_epoch;
}

void OrbitCamera::SetPreset(CameraPreset preset, bool snap) noexcept {
    m_preset = preset;
    const PresetParams params = ParamsForPreset(preset);
    m_target_pitch_rad = params.pitch_rad;
    m_target_distance = params.distance;
    m_focal_length = params.focal_length;
    if (snap) {
        m_current_pitch_rad = params.pitch_rad;
        m_current_distance = params.distance;
    }
}

void OrbitCamera::SetYawDegrees(i32 yaw_deg, bool snap) noexcept {
    m_target_yaw_deg = NormalizeYawInt(yaw_deg);
    if (snap) m_current_yaw_deg = static_cast<f32>(m_target_yaw_deg);
}

void OrbitCamera::StepNext() noexcept {
    m_target_yaw_deg = NormalizeYawInt(m_target_yaw_deg + kYawStepDeg);
}

void OrbitCamera::StepPrevious() noexcept {
    m_target_yaw_deg = NormalizeYawInt(m_target_yaw_deg + kFullCircleDeg - kYawStepDeg);
}

void OrbitCamera::Update(f64 dt, u32 pressed_mask, Vec3 desired_target) noexcept {
    if ((pressed_mask & openbof::kInputNext) != 0u) StepNext();
    if ((pressed_mask & openbof::kInputPrevious) != 0u) StepPrevious();

    const f32 yaw_delta = ShortestAngleDelta(m_current_yaw_deg, static_cast<f32>(m_target_yaw_deg));
    if (std::abs(yaw_delta) <= kAngleSnapEpsilonDeg) {
        m_current_yaw_deg = static_cast<f32>(m_target_yaw_deg);
    } else {
        const f32 alpha = EaseFactor(kYawEaseRate, dt);
        m_current_yaw_deg = NormalizeYawFloat(m_current_yaw_deg + yaw_delta * alpha);
    }

    const f32 param_alpha = EaseFactor(kParamEaseRate, dt);
    m_current_pitch_rad += (m_target_pitch_rad - m_current_pitch_rad) * param_alpha;
    m_current_distance += (m_target_distance - m_current_distance) * param_alpha;

    const f32 target_alpha = EaseFactor(kTargetEaseRate, dt);
    m_current_target.x += (desired_target.x - m_current_target.x) * target_alpha;
    m_current_target.y += (desired_target.y - m_current_target.y) * target_alpha;
    m_current_target.z += (desired_target.z - m_current_target.z) * target_alpha;
}

CameraBasis OrbitCamera::Basis() const noexcept {
    const f32 yaw_rad = m_current_yaw_deg * kDegToRad;
    const f32 s = std::sin(yaw_rad);
    const f32 c = std::cos(yaw_rad);
    return {
        .right = {c, -s},
        .forward = {-s, -c},
    };
}

Vec3 OrbitCamera::EyePosition() const noexcept {
    const f32 yaw_rad = m_current_yaw_deg * kDegToRad;
    const f32 horiz = std::cos(m_current_pitch_rad) * m_current_distance;
    const f32 vert = -std::sin(m_current_pitch_rad) * m_current_distance;
    return {
        m_current_target.x + std::sin(yaw_rad) * horiz,
        m_current_target.y + std::max(0.0f, vert),
        m_current_target.z + std::cos(yaw_rad) * horiz,
    };
}

openbof::CameraView OrbitCamera::ToCameraView(bool allow_widescreen) const noexcept {
    return openbof::CameraView{
        {m_current_target.x, m_current_target.y, m_current_target.z},
        {m_current_pitch_rad, 0.0f, m_current_yaw_deg * kDegToRad},
        {0.0f, 0.0f, 0.0f, 1.0f},
        m_current_distance,
        m_focal_length,
        kDefaultNearPlane,
        kDefaultFarPlane,
        m_cut_epoch,
        allow_widescreen,
    };
}

} // namespace bof3
