#include <engine/client/interpolation.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace client {

namespace {

constexpr f64 kVsyncJitterSnapSec = 0.00025;
constexpr f64 kVsyncSnapMaxSimFraction = 0.025;
constexpr f64 kAccumEpsilonFactor = 1e-9;
constexpr f32 kQuatLenSqEps = 1e-12f;
constexpr f32 kVecLenEps = 1e-6f;
constexpr f32 kAlmostParallelDot = 0.9999f;
constexpr f32 kMinValidFovRad = 0.01f;
constexpr f32 kMaxValidFovRad = std::numbers::pi_v<f32> - 0.01f;
constexpr f32 kDefaultVerticalFovRad = std::numbers::pi_v<f32> / 3.0f;
constexpr std::array<f64, 7> kHarmonicRatios = {1.0 / 12.0, 1.0 / 8.0, 0.25, 1.0 / 3.0, 0.5, 1.0, 2.0};

[[nodiscard]] f32 SanitizeAlpha(f32 alpha) noexcept {
    if (!std::isfinite(alpha)) return 0.0f;
    return std::clamp(alpha, 0.0f, 1.0f);
}

[[nodiscard]] f64 SanitizeAlpha(f64 alpha) noexcept {
    if (!std::isfinite(alpha)) return 0.0;
    return std::clamp(alpha, 0.0, 1.0);
}

[[nodiscard]] Quat NormalizeOrIdentity(const Quat& q) noexcept {
    const f32 len_sq = math::Dot(q, q);
    if (!std::isfinite(len_sq) || len_sq <= kQuatLenSqEps) {
        return Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    return math::Normalize(q);
}

[[nodiscard]] Quat SlerpShortestArc(const Quat& from, const Quat& to, f32 t) noexcept {
    const Quat a = NormalizeOrIdentity(from);
    Quat b = NormalizeOrIdentity(to);

    f32 cos_theta = math::Dot(a, b);
    if (cos_theta < 0.0f) {
        b = -b;
        cos_theta = -cos_theta;
    }

    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;

    if (cos_theta > kAlmostParallelDot) {
        const Quat blended{
            a.w + (b.w - a.w) * t,
            a.x + (b.x - a.x) * t,
            a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t,
        };
        return NormalizeOrIdentity(blended);
    }

    return math::Slerp(a, b, t);
}

[[nodiscard]] Vec3 OrthogonalUnitAxis(const Vec3& u) noexcept {
    const Vec3 ref = std::abs(u.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 axis = math::Cross(u, ref);
    const f32 len = math::Length(axis);
    return len > kVecLenEps ? (axis / len) : Vec3{0.0f, 1.0f, 0.0f};
}

[[nodiscard]] Vec3 SlerpUnitVector(const Vec3& u0, const Vec3& u1, f32 t) noexcept {
    if (t <= 0.0f) return u0;
    if (t >= 1.0f) return u1;

    const f32 cos_theta = std::clamp(math::Dot(u0, u1), -1.0f, 1.0f);
    if (cos_theta > kAlmostParallelDot) {
        const Vec3 lerped = math::Lerp(u0, u1, t);
        const f32 len = math::Length(lerped);
        return len > kVecLenEps ? (lerped / len) : u0;
    }
    if (cos_theta < -kAlmostParallelDot) {
        const Vec3 axis = OrthogonalUnitAxis(u0);
        const f32 half_angle = 0.5f * std::numbers::pi_v<f32> * t;
        const f32 s = std::sin(half_angle);
        const Quat q{std::cos(half_angle), axis.x * s, axis.y * s, axis.z * s};
        return q * u0;
    }

    const f32 theta = std::acos(cos_theta);
    const f32 inv_sin = 1.0f / std::sin(theta);
    const f32 w0 = std::sin((1.0f - t) * theta) * inv_sin;
    const f32 w1 = std::sin(t * theta) * inv_sin;
    const Vec3 arc = u0 * w0 + u1 * w1;
    const f32 len = math::Length(arc);
    return len > kVecLenEps ? (arc / len) : u0;
}

[[nodiscard]] f32 LerpAngleShortest(f32 a, f32 b, f32 t) noexcept {
    return math::LerpAngleShortest(a, b, t);
}

[[nodiscard]] f64 SnapElapsedToHarmonic(f64 elapsed_seconds, f64 sim_dt) noexcept {
    const f64 snap_tol = std::min(kVsyncJitterSnapSec, sim_dt * kVsyncSnapMaxSimFraction);
    for (const f64 ratio : kHarmonicRatios) {
        const f64 target = sim_dt * ratio;
        if (std::abs(elapsed_seconds - target) <= snap_tol) {
            return target;
        }
    }
    return elapsed_seconds;
}

[[nodiscard]] bool IsFiniteVec3(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] bool IsValidFovRad(f32 fov_rad) noexcept {
    return std::isfinite(fov_rad) && fov_rad > 0.0f && fov_rad < std::numbers::pi_v<f32>;
}

[[nodiscard]] bool IsWithinFrustumAxis(f32 coord, f32 depth, f32 radius, f32 fov_rad, f32 guard_band) noexcept {
    const f32 margin = std::isfinite(guard_band) ? std::max(0.0f, guard_band) : 0.0f;
    const f32 tan_half = std::tan(0.5f * fov_rad) * (1.0f + margin);
    const f32 plane_len = std::hypot(1.0f, tan_half);
    return std::abs(coord) <= (depth * tan_half + radius * plane_len);
}

} // namespace

void CapturePrevTransforms(entt::registry& registry) {
    registry.view<const sim::Transform, sim::PrevTransform>().each(
        [](const auto& tr, auto& prev) noexcept { prev = sim::PrevTransform{tr.position, tr.rotation, tr.scale}; });

    auto& prev_pool = registry.storage<sim::PrevTransform>();
    for (const auto [e, tr] : registry.view<const sim::Transform>(entt::exclude<sim::PrevTransform>).each()) {
        prev_pool.emplace(e, sim::PrevTransform{tr.position, tr.rotation, tr.scale});
    }
}

InterpolatedTransform InterpolateTransform(const sim::PrevTransform& prev, const sim::Transform& curr, bool teleported,
                                           f32 alpha) noexcept {
    if (teleported) {
        return InterpolatedTransform{curr.position, curr.rotation, curr.scale};
    }

    const f32 t = SanitizeAlpha(alpha);
    return InterpolatedTransform{
        math::Lerp(prev.position, curr.position, t),
        SlerpShortestArc(prev.rotation, curr.rotation, t),
        math::Lerp(prev.scale, curr.scale, t),
    };
}

MutSpan<PresentedTransformEntry> PresentInterpolated(entt::registry& registry, f64 alpha,
                                                     MutSpan<PresentedTransformEntry> out, bool clear_teleported) {
    const f32 t = static_cast<f32>(SanitizeAlpha(alpha));
    const auto& const_reg = std::as_const(registry);
    const auto* teleported_pool = const_reg.storage<sim::Teleported>();
    const auto* prev_pool = const_reg.storage<sim::PrevTransform>();
    const bool has_teleported = teleported_pool != nullptr && !teleported_pool->empty();

    auto view = const_reg.view<const sim::Transform>();
    usize written = 0u;
    const usize cap = out.size();

    for (const auto [e, curr] : view.each()) {
        if (written >= cap) break;
        const bool is_teleported = has_teleported && teleported_pool->contains(e);
        const bool has_prev = prev_pool != nullptr && prev_pool->contains(e);

        if (is_teleported || !has_prev) {
            out[written++] =
                PresentedTransformEntry{e, InterpolatedTransform{curr.position, curr.rotation, curr.scale}};
        } else {
            out[written++] = PresentedTransformEntry{e, InterpolateTransform(prev_pool->get(e), curr, false, t)};
        }
    }

    if (clear_teleported && has_teleported) {
        registry.clear<sim::Teleported>();
    }
    return out.subspan(0u, written);
}

MutSpan<PresentedTransformEntry> PresentInterpolated(entt::registry& registry, f64 alpha, core::VirtualArena& arena,
                                                     bool clear_teleported) {
    const auto view = std::as_const(registry).view<const sim::Transform>();
    const usize count = view.size();
    if (count == 0u) {
        if (clear_teleported) registry.clear<sim::Teleported>();
        return {};
    }
    MutSpan<PresentedTransformEntry> slice = arena.AllocSpanNoZero<PresentedTransformEntry>(count);
    return PresentInterpolated(registry, alpha, slice, clear_teleported);
}

CameraState InterpolateCamera(const CameraState& prev, const CameraState& curr, bool teleported, f32 alpha) noexcept {
    if (teleported || prev.cut_epoch != curr.cut_epoch) return curr;
    const f32 t = SanitizeAlpha(alpha);

    const Vec3 interp_target = math::Lerp(prev.target, curr.target, t);
    const Quat interp_orient = SlerpShortestArc(prev.orientation, curr.orientation, t);
    const f32 interp_yaw = LerpAngleShortest(prev.yaw_rad, curr.yaw_rad, t);
    const f32 interp_pitch = std::lerp(prev.pitch_rad, curr.pitch_rad, t);
    const f32 interp_dist = std::lerp(prev.distance, curr.distance, t);
    const Vec3 interp_pan = math::Lerp(prev.pan_offset, curr.pan_offset, t);

    Vec3 interp_pos = math::Lerp(prev.position, curr.position, t);
    if (prev.use_orbit_se3 || curr.use_orbit_se3) {
        const Vec3 r0 = prev.position - prev.target;
        const Vec3 r1 = curr.position - curr.target;
        const f32 d0 = math::Length(r0);
        const f32 d1 = math::Length(r1);
        if (d0 > kVecLenEps && d1 > kVecLenEps) {
            const Vec3 arc_dir = SlerpUnitVector(r0 / d0, r1 / d1, t);
            interp_pos = interp_target + arc_dir * std::lerp(d0, d1, t);
        }
    }

    return CameraState{
        interp_pos,    interp_yaw,     interp_pitch,
        interp_dist,   interp_pan,     interp_target,
        interp_orient, curr.cut_epoch, prev.use_orbit_se3 || curr.use_orbit_se3,
    };
}

SpriteCelState InterpolateSpriteCel(const SpriteCelState& prev, const SpriteCelState& curr, bool teleported,
                                    f32 alpha) noexcept {
    if (teleported || prev.cut_epoch != curr.cut_epoch) return curr;
    const f32 t = SanitizeAlpha(alpha);
    const bool step_cel = t >= 1.0f;
    return SpriteCelState{
        math::Lerp(prev.position, curr.position, t), math::Lerp(prev.scale, curr.scale, t),
        step_cel ? curr.cel_index : prev.cel_index,  step_cel ? curr.flip_x : prev.flip_x,
        step_cel ? curr.flip_y : prev.flip_y,        curr.cut_epoch,
    };
}

ViewportProjection ComputeViewportProjection(u32 viewport_w, u32 viewport_h, f32 base_vertical_fov_rad,
                                             f32 guard_band) noexcept {
    f32 aspect = kBaseAspectRatio;
    if (viewport_w > 0u && viewport_h > 0u) {
        const f32 raw_aspect = static_cast<f32>(viewport_w) / static_cast<f32>(viewport_h);
        if (std::isfinite(raw_aspect) && raw_aspect > 0.0f) {
            aspect = raw_aspect;
        }
    }

    const f32 vfov = std::isfinite(base_vertical_fov_rad)
                         ? std::clamp(base_vertical_fov_rad, kMinValidFovRad, kMaxValidFovRad)
                         : kDefaultVerticalFovRad;
    const f32 hfov = 2.0f * std::atan(std::tan(0.5f * vfov) * aspect);

    const f32 margin = std::isfinite(guard_band) ? std::max(0.0f, guard_band) : 0.0f;
    return ViewportProjection{aspect, vfov, hfov, margin, margin};
}

bool IsSphereVisible(const ViewportProjection& proj, Vec3 view_space_pos, f32 radius, f32 near_z, f32 far_z) noexcept {
    const bool valid_inputs = IsFiniteVec3(view_space_pos) && std::isfinite(radius) && std::isfinite(near_z) &&
                              std::isfinite(far_z) && near_z <= far_z;
    if (!valid_inputs || !IsValidFovRad(proj.horizontal_fov_rad) || !IsValidFovRad(proj.vertical_fov_rad)) {
        return false;
    }

    const f32 r = std::max(0.0f, radius);
    const f32 depth = -view_space_pos.z;
    if (depth + r < near_z || depth - r > far_z) {
        return false;
    }

    if (!IsWithinFrustumAxis(view_space_pos.x, depth, r, proj.horizontal_fov_rad, proj.guard_band_margin_x)) {
        return false;
    }
    return IsWithinFrustumAxis(view_space_pos.y, depth, r, proj.vertical_fov_rad, proj.guard_band_margin_y);
}

StepResult FixedTimestepClock::Advance(f64 elapsed_seconds) noexcept {
    if (!std::isfinite(m_accumulator)) {
        m_accumulator = 0.0;
    }
    if (!std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0) {
        return StepResult{0u, Alpha()};
    }

    const f64 snapped_elapsed = SnapElapsedToHarmonic(elapsed_seconds, m_sim_dt);
    m_accumulator += snapped_elapsed;
    const f64 max_accum = m_sim_dt * static_cast<f64>(m_max_catchup);
    m_accumulator = std::min(m_accumulator, max_accum);

    const f64 accum_eps = m_sim_dt * kAccumEpsilonFactor;
    u32 ticks = 0u;
    while (m_accumulator + accum_eps >= m_sim_dt && ticks < m_max_catchup) {
        m_accumulator = std::max(0.0, m_accumulator - m_sim_dt);
        ++ticks;
    }
    if (m_accumulator < accum_eps) {
        m_accumulator = 0.0;
    }
    return StepResult{ticks, Alpha()};
}

void LateLatchInput::Publish(u32 held_mask, u32 pressed_mask, f32 move_x, f32 move_y) noexcept {
    m_held.store(held_mask, std::memory_order_release);
    m_move_x.store(move_x, std::memory_order_release);
    m_move_y.store(move_y, std::memory_order_release);
    if (pressed_mask != 0u) {
        m_pressed_accum.fetch_or(pressed_mask, std::memory_order_acq_rel);
    }
}

sim::InputSnapshot LateLatchInput::Latch(bool enabled, sim::InputSnapshot deterministic_fallback) noexcept {
    if (!enabled) return deterministic_fallback;
    sim::InputSnapshot snap{};
    snap.held_mask = m_held.load(std::memory_order_acquire);
    snap.pressed_mask = m_pressed_accum.exchange(0u, std::memory_order_acq_rel);
    snap.move_x = m_move_x.load(std::memory_order_acquire);
    snap.move_y = m_move_y.load(std::memory_order_acquire);
    return snap;
}

void LateLatchInput::clear() noexcept {
    m_held.store(0u, std::memory_order_release);
    m_pressed_accum.store(0u, std::memory_order_release);
    m_move_x.store(0.0f, std::memory_order_release);
    m_move_y.store(0.0f, std::memory_order_release);
}

} // namespace client
