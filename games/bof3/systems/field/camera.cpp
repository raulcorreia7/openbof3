#include <bof3/systems/field/camera.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3::field {
namespace {

constexpr f32 kDefaultTargetLerp = 0.25f;
constexpr f64 kDefaultTargetLerpF64 = 0.25;
constexpr f32 kDistanceLerp = 0.15f;
constexpr f64 kContinuousStepRad = static_cast<f64>(kAreaCameraStep) * kPsxAngleToRadF64;
constexpr f64 kMinPitchRad = static_cast<f64>(kAreaCameraMinPitch) * kPsxAngleToRadF64;
constexpr f64 kMaxPitchRad = static_cast<f64>(kAreaCameraMaxPitch) * kPsxAngleToRadF64;
constexpr f64 kQuarterTurnRad = std::numbers::pi_v<f64> * 0.5;
constexpr f64 kTwoPiF64 = 2.0 * std::numbers::pi_v<f64>;
constexpr f64 kContinuousEaseAlpha = 0.2;
constexpr f64 kAnalogDeadzone = 1e-4;
constexpr f32 kMinSwirlZoom = 0.25f;
constexpr f32 kHalfPiF32 = math::kPi * 0.5f;
constexpr f64 kHalfPiF64 = std::numbers::pi_v<f64> * 0.5;
constexpr i32 kPsxHalfTurn = (FieldCamera::kPsxAngleMask + 1) / 2;

// Convert PS1 pitch (measured from straight-down: 0 = top-down, -1024 = horizontal,
// rest -682 = -60 deg) into Y-up orbital elevation angle (-30.06 deg at rest -> classic 2:1 isometric).
[[nodiscard]] f32 OrbitalElevationPitch(f32 psx_pitch_rad) noexcept {
    return -(kHalfPiF32 + psx_pitch_rad);
}

[[nodiscard]] f64 OrbitalElevationPitchF64(f64 psx_pitch_rad) noexcept {
    return -(kHalfPiF64 + psx_pitch_rad);
}

[[nodiscard]] f64 WrapAngleRad(f64 angle) noexcept {
    f64 wrapped = std::fmod(angle, kTwoPiF64);
    if (wrapped < 0.0) wrapped += kTwoPiF64;
    return wrapped;
}

[[nodiscard]] f64 ShortestAngleDelta(f64 current, f64 target) noexcept {
    f64 delta = std::fmod(target - current + std::numbers::pi_v<f64>, kTwoPiF64);
    if (delta < 0.0) delta += kTwoPiF64;
    return delta - std::numbers::pi_v<f64>;
}

[[nodiscard]] i16 StepPsxAngle(i16 current, i16 target, i16 step) noexcept {
    if (current < target) {
        const i32 next = static_cast<i32>(current) + step;
        return next > target ? target : static_cast<i16>(next);
    }
    if (current > target) {
        const i32 next = static_cast<i32>(current) - step;
        return next < target ? target : static_cast<i16>(next);
    }
    return current;
}

} // namespace

void BattleSwirlTransition::Start() noexcept {
    m_phase = SwirlPhase::Flash;
    m_frame = 0u;
}

void BattleSwirlTransition::Reset() noexcept {
    m_phase = SwirlPhase::Idle;
    m_frame = 0u;
}

void BattleSwirlTransition::Tick() noexcept {
    if (m_phase == SwirlPhase::Idle || m_phase == SwirlPhase::Complete) {
        return;
    }
    ++m_frame;
    if (m_phase == SwirlPhase::Flash && m_frame >= kFlashFrames) {
        m_phase = SwirlPhase::Swirl;
        m_frame = 0u;
    } else if (m_phase == SwirlPhase::Swirl && m_frame >= kSwirlFrames) {
        m_phase = SwirlPhase::Hold;
        m_frame = 0u;
    } else if (m_phase == SwirlPhase::Hold && m_frame >= kHoldFrames) {
        m_phase = SwirlPhase::Complete;
        m_frame = 0u;
    }
}

f32 BattleSwirlTransition::Progress() const noexcept {
    switch (m_phase) {
    case SwirlPhase::Idle:
        return 0.0f;
    case SwirlPhase::Flash:
        return static_cast<f32>(m_frame) / static_cast<f32>(kFlashFrames);
    case SwirlPhase::Swirl:
        return static_cast<f32>(m_frame) / static_cast<f32>(kSwirlFrames);
    case SwirlPhase::Hold:
    case SwirlPhase::Complete:
        return 1.0f;
    }
    return 0.0f;
}

f32 BattleSwirlTransition::SpinRadians() const noexcept {
    if (m_phase == SwirlPhase::Swirl) {
        return Progress() * kMaxSwirlSpinRad;
    }
    if (m_phase == SwirlPhase::Hold || m_phase == SwirlPhase::Complete) {
        return kMaxSwirlSpinRad;
    }
    return 0.0f;
}

f32 BattleSwirlTransition::ZoomScale() const noexcept {
    if (m_phase == SwirlPhase::Swirl) {
        return 1.0f + Progress() * (kMaxSwirlZoom - 1.0f);
    }
    if (m_phase == SwirlPhase::Hold || m_phase == SwirlPhase::Complete) {
        return kMaxSwirlZoom;
    }
    return 1.0f;
}

f32 BattleSwirlTransition::FlashAlpha() const noexcept {
    if (m_phase == SwirlPhase::Flash) {
        return 1.0f - Progress();
    }
    return 0.0f;
}

void FieldCamera::SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept {
    m_precision = policy;
    if (m_precision.IsRetailParity()) {
        m_pitch_rad = static_cast<f64>(m_pitch_psx) * kPsxAngleToRadF64;
        m_yaw_rad = static_cast<f64>(m_yaw_psx) * kPsxAngleToRadF64;
        m_rest_yaw_rad = static_cast<f64>(m_rest_yaw_psx) * kPsxAngleToRadF64;
    }
}

void FieldCamera::Reset(Vec3 target, i16 yaw, i16 pitch) noexcept {
    m_target = target;
    m_target_precise = DVec3{static_cast<f64>(target.x), static_cast<f64>(target.y), static_cast<f64>(target.z)};
    m_pitch_psx = pitch;
    m_yaw_psx = yaw;
    m_rest_yaw_psx = yaw;
    m_pitch_rad = static_cast<f64>(pitch) * kPsxAngleToRadF64;
    m_yaw_rad = static_cast<f64>(yaw) * kPsxAngleToRadF64;
    m_rest_yaw_rad = static_cast<f64>(yaw) * kPsxAngleToRadF64;
    m_distance = kRetailDistanceTiles;
    m_ease_yaw_positive = false;
    ++m_cut_epoch;
}

void FieldCamera::ResetPrecise(DVec3 target, f64 yaw_rad, f64 pitch_rad) noexcept {
    m_target_precise = target;
    m_target = Vec3{static_cast<f32>(target.x), static_cast<f32>(target.y), static_cast<f32>(target.z)};
    m_pitch_rad = std::clamp(pitch_rad, kMinPitchRad, kMaxPitchRad);
    m_yaw_rad = WrapAngleRad(yaw_rad);
    m_rest_yaw_rad = m_yaw_rad;
    m_pitch_psx = static_cast<i16>(std::lround(m_pitch_rad / kPsxAngleToRadF64));
    m_yaw_psx = static_cast<i16>(bof3::core::Angle12::FromRadians(static_cast<f32>(m_yaw_rad)).raw);
    m_rest_yaw_psx = m_yaw_psx;
    m_distance = kRetailDistanceTiles;
    m_ease_yaw_positive = false;
    ++m_cut_epoch;
}

void FieldCamera::SnapCut(Vec3 target) noexcept {
    m_target = target;
    m_target_precise = DVec3{static_cast<f64>(target.x), static_cast<f64>(target.y), static_cast<f64>(target.z)};
    ++m_cut_epoch;
}

void FieldCamera::SnapCutPrecise(DVec3 target) noexcept {
    m_target_precise = target;
    m_target = Vec3{static_cast<f32>(target.x), static_cast<f32>(target.y), static_cast<f32>(target.z)};
    ++m_cut_epoch;
}

void FieldCamera::SetZones(std::vector<CameraZone> zones) {
    m_zones = std::move(zones);
}

void FieldCamera::OrbitByPad(const CameraInput& input) noexcept {
    if (input.down && m_pitch_psx >= kAreaCameraMinPitch) {
        m_pitch_psx = static_cast<i16>(m_pitch_psx - kAreaCameraStep);
    }
    if (input.up && m_pitch_psx < kAreaCameraMaxPitch) {
        m_pitch_psx = static_cast<i16>(m_pitch_psx + kAreaCameraStep);
    }
    // Pad limits rotate with the camera after a quarter turn.
    const i32 offset = ((m_yaw_psx - m_rest_yaw_psx + kPsxHalfTurn) & kPsxAngleMask) - kPsxHalfTurn;
    const i32 delta = (static_cast<i32>(input.right) - static_cast<i32>(input.left)) * kAreaCameraStep;
    const i32 next =
        std::clamp(offset + delta, kAreaCameraMinYaw - kAreaCameraRestYaw, kAreaCameraMaxYaw - kAreaCameraRestYaw);
    m_yaw_psx = static_cast<i16>((m_rest_yaw_psx + next) & kPsxAngleMask);
}

void FieldCamera::EaseToRest(i16 rest_pitch, i16 rest_yaw) noexcept {
    m_pitch_psx = StepPsxAngle(m_pitch_psx, rest_pitch, kAreaCameraStep);
    const i32 delta = ((rest_yaw - m_yaw_psx + kPsxHalfTurn) & kPsxAngleMask) - kPsxHalfTurn;
    const i32 step = std::clamp<i32>(delta, -kAreaCameraStep, kAreaCameraStep);
    m_yaw_psx = static_cast<i16>((m_yaw_psx + step) & kPsxAngleMask);
}

void FieldCamera::OrbitContinuous(const CameraInput& input) noexcept {
    f64 yaw_axis = static_cast<f64>(std::clamp(input.analog_yaw, -1.0f, 1.0f));
    f64 pitch_axis = static_cast<f64>(std::clamp(input.analog_pitch, -1.0f, 1.0f));
    if (std::abs(yaw_axis) < kAnalogDeadzone) {
        yaw_axis = (input.right ? 1.0 : 0.0) - (input.left ? 1.0 : 0.0);
    }
    if (std::abs(pitch_axis) < kAnalogDeadzone) {
        pitch_axis = (input.up ? 1.0 : 0.0) - (input.down ? 1.0 : 0.0);
    }
    m_yaw_rad = WrapAngleRad(m_yaw_rad + yaw_axis * kContinuousStepRad);
    m_pitch_rad = std::clamp(m_pitch_rad + pitch_axis * kContinuousStepRad, kMinPitchRad, kMaxPitchRad);
}

void FieldCamera::EaseContinuousToRest(f64 rest_pitch_rad, f64 rest_yaw_rad) noexcept {
    m_pitch_rad += (rest_pitch_rad - m_pitch_rad) * kContinuousEaseAlpha;
    m_yaw_rad = WrapAngleRad(m_yaw_rad + ShortestAngleDelta(m_yaw_rad, rest_yaw_rad) * kContinuousEaseAlpha);
}

void FieldCamera::TickPrecise(const CameraInput& input, DVec3 focus_target) noexcept {
    if (m_precision.IsRetailParity()) {
        Tick(input, Vec3{static_cast<f32>(focus_target.x), static_cast<f32>(focus_target.y),
                         static_cast<f32>(focus_target.z)});
        return;
    }

    m_target_precise = m_target_precise + (focus_target - m_target_precise) * kDefaultTargetLerpF64;
    m_target = Vec3{static_cast<f32>(m_target_precise.x), static_cast<f32>(m_target_precise.y),
                    static_cast<f32>(m_target_precise.z)};

    f64 zone_pitch = static_cast<f64>(kAreaCameraRestPitch) * kPsxAngleToRadF64;
    f64 zone_yaw = m_rest_yaw_rad;
    f32 zone_dist = kRetailDistanceTiles;
    bool zone_locked = false;

    for (const auto& zone : m_zones) {
        if (focus_target.x >= static_cast<f64>(zone.min_xz.x) && focus_target.x <= static_cast<f64>(zone.max_xz.x) &&
            focus_target.z >= static_cast<f64>(zone.min_xz.y) && focus_target.z <= static_cast<f64>(zone.max_xz.y)) {
            zone_pitch = static_cast<f64>(zone.target_pitch) * kPsxAngleToRadF64;
            zone_yaw = static_cast<f64>(zone.target_yaw) * kPsxAngleToRadF64;
            zone_dist = zone.target_distance;
            zone_locked = zone.lock_orbit;
            break;
        }
    }

    m_distance += (zone_dist - m_distance) * kDistanceLerp;

    const bool has_analog = std::abs(static_cast<f64>(input.analog_yaw)) >= kAnalogDeadzone ||
                            std::abs(static_cast<f64>(input.analog_pitch)) >= kAnalogDeadzone;

    if (!zone_locked && input.snap_right_90) {
        m_rest_yaw_rad = WrapAngleRad(m_rest_yaw_rad + kQuarterTurnRad);
        m_yaw_rad = m_rest_yaw_rad;
    } else if (!zone_locked && input.snap_left_90) {
        m_rest_yaw_rad = WrapAngleRad(m_rest_yaw_rad - kQuarterTurnRad);
        m_yaw_rad = m_rest_yaw_rad;
    } else if (!zone_locked && (input.view_held || has_analog)) {
        OrbitContinuous(input);
        m_rest_yaw_rad = m_yaw_rad;
    } else {
        EaseContinuousToRest(zone_pitch, zone_yaw);
    }

    m_pitch_psx = static_cast<i16>(std::lround(m_pitch_rad / kPsxAngleToRadF64));
    m_yaw_psx = static_cast<i16>(bof3::core::Angle12::FromRadians(static_cast<f32>(m_yaw_rad)).raw);
    m_rest_yaw_psx = static_cast<i16>(bof3::core::Angle12::FromRadians(static_cast<f32>(m_rest_yaw_rad)).raw);
}

void FieldCamera::Tick(const CameraInput& input, Vec3 focus_target) noexcept {
    if (m_precision.IsModernContinuous()) {
        TickPrecise(input, DVec3{static_cast<f64>(focus_target.x), static_cast<f64>(focus_target.y),
                                 static_cast<f64>(focus_target.z)});
        return;
    }

    m_target = m_target + (focus_target - m_target) * kDefaultTargetLerp;
    m_target_precise = DVec3{static_cast<f64>(m_target.x), static_cast<f64>(m_target.y), static_cast<f64>(m_target.z)};

    i16 zone_pitch = kAreaCameraRestPitch;
    i16 zone_yaw = m_rest_yaw_psx;
    f32 zone_dist = kRetailDistanceTiles;
    bool zone_locked = false;

    for (const auto& zone : m_zones) {
        if (focus_target.x >= zone.min_xz.x && focus_target.x <= zone.max_xz.x && focus_target.z >= zone.min_xz.y &&
            focus_target.z <= zone.max_xz.y) {
            zone_pitch = zone.target_pitch;
            zone_yaw = zone.target_yaw;
            zone_dist = zone.target_distance;
            zone_locked = zone.lock_orbit;
            break;
        }
    }

    m_distance += (zone_dist - m_distance) * kDistanceLerp;

    if (!zone_locked && input.snap_right_90) {
        m_rest_yaw_psx = static_cast<i16>((m_rest_yaw_psx + kPsxQuarterTurn) & kPsxAngleMask);
        m_yaw_psx = m_rest_yaw_psx;
        m_yaw_rad = static_cast<f64>(m_yaw_psx) * kPsxAngleToRadF64;
        m_rest_yaw_rad = m_yaw_rad;
        return;
    }
    if (!zone_locked && input.snap_left_90) {
        m_rest_yaw_psx = static_cast<i16>((m_rest_yaw_psx - kPsxQuarterTurn) & kPsxAngleMask);
        m_yaw_psx = m_rest_yaw_psx;
        m_yaw_rad = static_cast<f64>(m_yaw_psx) * kPsxAngleToRadF64;
        m_rest_yaw_rad = m_yaw_rad;
        return;
    }

    if (!zone_locked && input.view_held) {
        OrbitByPad(input);
    } else {
        EaseToRest(zone_pitch, zone_yaw);
    }
    m_pitch_rad = static_cast<f64>(m_pitch_psx) * kPsxAngleToRadF64;
    m_yaw_rad = static_cast<f64>(m_yaw_psx) * kPsxAngleToRadF64;
    m_rest_yaw_rad = static_cast<f64>(m_rest_yaw_psx) * kPsxAngleToRadF64;
}

Vec3 FieldCamera::EyePosition() const noexcept {
    const f32 elev = OrbitalElevationPitch(PitchRadians());
    const f32 yaw = YawRadians();
    const f32 horiz = std::cos(elev) * m_distance;
    return Vec3{
        m_target.x + std::sin(yaw) * horiz,
        m_target.y - std::sin(elev) * m_distance,
        m_target.z + std::cos(yaw) * horiz,
    };
}

DVec3 FieldCamera::EyePositionPrecise() const noexcept {
    const f64 pitch =
        m_precision.IsModernContinuous() ? m_pitch_rad : static_cast<f64>(m_pitch_psx) * kPsxAngleToRadF64;
    const f64 elev = OrbitalElevationPitchF64(pitch);
    const f64 yaw = m_precision.IsModernContinuous() ? m_yaw_rad : static_cast<f64>(m_yaw_psx) * kPsxAngleToRadF64;
    const f64 dist = static_cast<f64>(m_distance);
    const f64 horiz = std::cos(elev) * dist;
    return DVec3{
        m_target_precise.x + std::sin(yaw) * horiz,
        m_target_precise.y - std::sin(elev) * dist,
        m_target_precise.z + std::cos(yaw) * horiz,
    };
}

sdk::CameraView FieldCamera::ToCameraView(bool allow_widescreen, const BattleSwirlTransition* swirl) const noexcept {
    const f32 swirl_spin = swirl != nullptr ? swirl->SpinRadians() : 0.0f;
    const f32 swirl_zoom = swirl != nullptr ? swirl->ZoomScale() : 1.0f;
    const f32 yaw = YawRadians() + swirl_spin;
    const f32 pitch = OrbitalElevationPitch(PitchRadians());
    const f32 dist = m_distance / std::max(swirl_zoom, kMinSwirlZoom);

    sdk::CameraView view{};
    view.target = {m_target.x, m_target.y, m_target.z};
    view.angles = {pitch, 0.0f, yaw};
    view.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    view.distance = dist;
    view.focal_length = kRetailFocalLength;
    view.near_plane = kRetailNearPlane;
    view.far_plane = kRetailFarPlane;
    view.cut_epoch = m_cut_epoch;
    view.allow_widescreen = allow_widescreen;
    return view;
}

} // namespace bof3::field
