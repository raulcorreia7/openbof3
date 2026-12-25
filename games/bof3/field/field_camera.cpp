#include <bof3/field/field_camera.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3::field {
namespace {

constexpr f32 kDefaultTargetLerp = 0.25f;
constexpr f32 kDistanceLerp = 0.15f;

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

void FieldCamera::Reset(Vec3 target, i16 yaw, i16 pitch) noexcept {
    m_target = target;
    m_pitch_psx = pitch;
    m_yaw_psx = yaw;
    m_rest_yaw_psx = yaw;
    m_distance = kRetailDistanceTiles;
    m_ease_yaw_positive = false;
    ++m_cut_epoch;
}

void FieldCamera::SnapCut(Vec3 target) noexcept {
    m_target = target;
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
    if (input.right && m_yaw_psx < kAreaCameraMaxYaw) {
        m_yaw_psx = static_cast<i16>(m_yaw_psx + kAreaCameraStep);
    }
    if (input.left && m_yaw_psx >= kAreaCameraMinYaw) {
        m_yaw_psx = static_cast<i16>(m_yaw_psx - kAreaCameraStep);
    }
}

void FieldCamera::EaseToRest(i16 rest_pitch, i16 rest_yaw) noexcept {
    m_pitch_psx = StepPsxAngle(m_pitch_psx, rest_pitch, kAreaCameraStep);
    if (m_yaw_psx != rest_yaw) {
        if (!m_ease_yaw_positive && m_yaw_psx > rest_yaw) {
            m_yaw_psx = StepPsxAngle(m_yaw_psx, rest_yaw, kAreaCameraStep);
        } else if (m_ease_yaw_positive && m_yaw_psx < rest_yaw) {
            m_yaw_psx = StepPsxAngle(m_yaw_psx, rest_yaw, kAreaCameraStep);
        } else {
            m_yaw_psx = StepPsxAngle(m_yaw_psx, rest_yaw, kAreaCameraStep);
        }
    }
}

void FieldCamera::Tick(const CameraInput& input, Vec3 focus_target) noexcept {
    m_target = m_target + (focus_target - m_target) * kDefaultTargetLerp;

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
        return;
    }
    if (!zone_locked && input.snap_left_90) {
        m_rest_yaw_psx = static_cast<i16>((m_rest_yaw_psx - kPsxQuarterTurn) & kPsxAngleMask);
        m_yaw_psx = m_rest_yaw_psx;
        return;
    }

    if (!zone_locked && input.view_held) {
        OrbitByPad(input);
    } else {
        m_ease_yaw_positive = m_yaw_psx < zone_yaw;
        EaseToRest(zone_pitch, zone_yaw);
    }
}

Vec3 FieldCamera::EyePosition() const noexcept {
    const f32 pitch = PitchRadians();
    const f32 yaw = YawRadians();
    const f32 horiz = std::cos(pitch) * m_distance;
    return Vec3{
        m_target.x + std::sin(yaw) * horiz,
        m_target.y - std::sin(pitch) * m_distance,
        m_target.z + std::cos(yaw) * horiz,
    };
}

openbof::CameraView FieldCamera::ToCameraView(bool allow_widescreen,
                                              const BattleSwirlTransition* swirl) const noexcept {
    const f32 swirl_spin = swirl != nullptr ? swirl->SpinRadians() : 0.0f;
    const f32 swirl_zoom = swirl != nullptr ? swirl->ZoomScale() : 1.0f;
    const f32 yaw = YawRadians() + swirl_spin;
    const f32 pitch = PitchRadians();
    const f32 dist = m_distance / std::max(swirl_zoom, 0.25f);

    openbof::CameraView view{};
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
