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
constexpr f32 kAlmostParallelDot = 0.9999f;
constexpr f32 kMinValidFovRad = 0.01f;
constexpr f32 kMaxValidFovRad = std::numbers::pi_v<f32> - 0.01f;
constexpr f32 kDefaultVerticalFovRad = std::numbers::pi_v<f32> / 3.0f;
constexpr std::array<f64, 5> kHarmonicRatios = {0.25, 1.0 / 3.0, 0.5, 1.0, 2.0};

[[nodiscard]] f32 sanitize_alpha(f32 alpha) noexcept {
    if (!std::isfinite(alpha)) return 0.0f;
    return std::clamp(alpha, 0.0f, 1.0f);
}

[[nodiscard]] f64 sanitize_alpha(f64 alpha) noexcept {
    if (!std::isfinite(alpha)) return 0.0;
    return std::clamp(alpha, 0.0, 1.0);
}

[[nodiscard]] Quat normalize_or_identity(const Quat& q) noexcept {
    const f32 len_sq = glm::dot(q, q);
    if (!std::isfinite(len_sq) || len_sq <= kQuatLenSqEps) {
        return Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    return glm::normalize(q);
}

[[nodiscard]] Quat slerp_shortest_arc(const Quat& from, const Quat& to, f32 t) noexcept {
    const Quat a = normalize_or_identity(from);
    Quat b = normalize_or_identity(to);

    f32 cos_theta = glm::dot(a, b);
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
        return normalize_or_identity(blended);
    }

    return glm::slerp(a, b, t);
}

[[nodiscard]] f32 lerp_angle_shortest(f32 a, f32 b, f32 t) noexcept {
    constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
    if (!std::isfinite(a) || !std::isfinite(b)) {
        return std::isfinite(b) ? b : 0.0f;
    }
    const f32 diff = std::remainder(b - a, kTwoPi);
    return a + diff * t;
}

[[nodiscard]] f64 snap_elapsed_to_harmonic(f64 elapsed_seconds, f64 sim_dt) noexcept {
    const f64 snap_tol = std::min(kVsyncJitterSnapSec, sim_dt * kVsyncSnapMaxSimFraction);
    for (const f64 ratio : kHarmonicRatios) {
        const f64 target = sim_dt * ratio;
        if (std::abs(elapsed_seconds - target) <= snap_tol) {
            return target;
        }
    }
    return elapsed_seconds;
}

[[nodiscard]] bool is_finite_vec3(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] bool is_valid_fov_rad(f32 fov_rad) noexcept {
    return std::isfinite(fov_rad) && fov_rad > 0.0f && fov_rad < std::numbers::pi_v<f32>;
}

[[nodiscard]] bool is_within_frustum_axis(f32 coord, f32 depth, f32 radius, f32 fov_rad, f32 guard_band) noexcept {
    const f32 margin = std::isfinite(guard_band) ? std::max(0.0f, guard_band) : 0.0f;
    const f32 tan_half = std::tan(0.5f * fov_rad) * (1.0f + margin);
    const f32 plane_len = std::hypot(1.0f, tan_half);
    return std::abs(coord) <= (depth * tan_half + radius * plane_len);
}

} // namespace

void capture_prev_transforms(entt::registry& registry) {
    registry.view<const sim::Transform, sim::PrevTransform>().each(
        [](const auto& tr, auto& prev) noexcept { prev = sim::PrevTransform{tr.position, tr.rotation, tr.scale}; });

    auto& prev_pool = registry.storage<sim::PrevTransform>();
    for (const auto [e, tr] : registry.view<const sim::Transform>(entt::exclude<sim::PrevTransform>).each()) {
        prev_pool.emplace(e, sim::PrevTransform{tr.position, tr.rotation, tr.scale});
    }
}

InterpolatedTransform interpolate_transform(const sim::PrevTransform& prev, const sim::Transform& curr, bool teleported,
                                            f32 alpha) noexcept {
    if (teleported) {
        return InterpolatedTransform{curr.position, curr.rotation, curr.scale};
    }

    const f32 t = sanitize_alpha(alpha);
    return InterpolatedTransform{
        glm::mix(prev.position, curr.position, t),
        slerp_shortest_arc(prev.rotation, curr.rotation, t),
        glm::mix(prev.scale, curr.scale, t),
    };
}

void present_interpolated(entt::registry& registry, f64 alpha,
                          std::vector<std::pair<entt::entity, InterpolatedTransform>>& out, bool clear_teleported) {
    out.clear();
    const f32 t = static_cast<f32>(sanitize_alpha(alpha));

    const auto& const_reg = std::as_const(registry);
    const auto* teleported_pool = const_reg.storage<sim::Teleported>();
    const auto* prev_pool = const_reg.storage<sim::PrevTransform>();
    const bool has_teleported = teleported_pool != nullptr && !teleported_pool->empty();

    auto view = const_reg.view<const sim::Transform>();
    out.reserve(view.size());

    for (const auto [e, curr] : view.each()) {
        const bool is_teleported = has_teleported && teleported_pool->contains(e);
        const bool has_prev = prev_pool != nullptr && prev_pool->contains(e);

        if (is_teleported || !has_prev) {
            out.emplace_back(e, InterpolatedTransform{curr.position, curr.rotation, curr.scale});
        } else {
            out.emplace_back(e, interpolate_transform(prev_pool->get(e), curr, false, t));
        }
    }

    if (clear_teleported && has_teleported) {
        registry.clear<sim::Teleported>();
    }
}

CameraState interpolate_camera(const CameraState& prev, const CameraState& curr, bool teleported, f32 alpha) noexcept {
    if (teleported) return curr;
    const f32 t = sanitize_alpha(alpha);
    return CameraState{
        glm::mix(prev.position, curr.position, t),     lerp_angle_shortest(prev.yaw_rad, curr.yaw_rad, t),
        std::lerp(prev.pitch_rad, curr.pitch_rad, t),  std::lerp(prev.distance, curr.distance, t),
        glm::mix(prev.pan_offset, curr.pan_offset, t),
    };
}

ViewportProjection compute_viewport_projection(u32 viewport_w, u32 viewport_h, f32 base_vertical_fov_rad,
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

bool is_sphere_visible(const ViewportProjection& proj, Vec3 view_space_pos, f32 radius, f32 near_z,
                       f32 far_z) noexcept {
    const bool valid_inputs = is_finite_vec3(view_space_pos) && std::isfinite(radius) && std::isfinite(near_z) &&
                              std::isfinite(far_z) && near_z <= far_z;
    if (!valid_inputs || !is_valid_fov_rad(proj.horizontal_fov_rad) || !is_valid_fov_rad(proj.vertical_fov_rad)) {
        return false;
    }

    const f32 r = std::max(0.0f, radius);
    const f32 depth = -view_space_pos.z;
    if (depth + r < near_z || depth - r > far_z) {
        return false;
    }

    if (!is_within_frustum_axis(view_space_pos.x, depth, r, proj.horizontal_fov_rad, proj.guard_band_margin_x)) {
        return false;
    }
    return is_within_frustum_axis(view_space_pos.y, depth, r, proj.vertical_fov_rad, proj.guard_band_margin_y);
}

StepResult FixedTimestepClock::advance(f64 elapsed_seconds) noexcept {
    if (!std::isfinite(accumulator_)) {
        accumulator_ = 0.0;
    }
    if (!std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0) {
        return StepResult{0u, alpha()};
    }

    const f64 snapped_elapsed = snap_elapsed_to_harmonic(elapsed_seconds, sim_dt_);
    accumulator_ += snapped_elapsed;
    const f64 max_accum = sim_dt_ * static_cast<f64>(max_catchup_);
    accumulator_ = std::min(accumulator_, max_accum);

    const f64 accum_eps = sim_dt_ * kAccumEpsilonFactor;
    u32 ticks = 0u;
    while (accumulator_ + accum_eps >= sim_dt_ && ticks < max_catchup_) {
        accumulator_ = std::max(0.0, accumulator_ - sim_dt_);
        ++ticks;
    }
    if (accumulator_ < accum_eps) {
        accumulator_ = 0.0;
    }
    return StepResult{ticks, alpha()};
}

void LateLatchInput::publish(u32 held_mask, u32 pressed_mask, f32 move_x, f32 move_y) noexcept {
    held_.store(held_mask, std::memory_order_release);
    move_x_.store(move_x, std::memory_order_release);
    move_y_.store(move_y, std::memory_order_release);
    if (pressed_mask != 0u) {
        pressed_accum_.fetch_or(pressed_mask, std::memory_order_acq_rel);
    }
}

sim::InputSnapshot LateLatchInput::latch(bool enabled, sim::InputSnapshot deterministic_fallback) noexcept {
    if (!enabled) return deterministic_fallback;
    sim::InputSnapshot snap{};
    snap.held_mask = held_.load(std::memory_order_acquire);
    snap.pressed_mask = pressed_accum_.exchange(0u, std::memory_order_acq_rel);
    snap.move_x = move_x_.load(std::memory_order_acquire);
    snap.move_y = move_y_.load(std::memory_order_acquire);
    return snap;
}

void LateLatchInput::clear() noexcept {
    held_.store(0u, std::memory_order_release);
    pressed_accum_.store(0u, std::memory_order_release);
    move_x_.store(0.0f, std::memory_order_release);
    move_y_.store(0.0f, std::memory_order_release);
}

} // namespace client
