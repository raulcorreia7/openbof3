#include <engine/client/interpolation.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace engine::client {

void capture_prev_transforms(entt::registry& registry) {
    auto view = registry.view<const sim::Transform>();
    for (const entt::entity e : view) {
        const auto& tr = view.get<const sim::Transform>(e);
        registry.emplace_or_replace<sim::PrevTransform>(e, sim::PrevTransform{tr.position, tr.rotation, tr.scale});
    }
}

InterpolatedTransform interpolate_transform(const sim::PrevTransform& prev, const sim::Transform& curr, bool teleported,
                                            f32 alpha) noexcept {
    if (teleported) {
        return InterpolatedTransform{curr.position, curr.rotation, curr.scale};
    }

    const f32 t = std::clamp(alpha, 0.0f, 1.0f);
    return InterpolatedTransform{
        glm::mix(prev.position, curr.position, t),
        glm::slerp(prev.rotation, curr.rotation, t),
        glm::mix(prev.scale, curr.scale, t),
    };
}

void present_interpolated(entt::registry& registry, f64 alpha,
                          std::vector<std::pair<entt::entity, InterpolatedTransform>>& out, bool clear_teleported) {
    out.clear();
    const f32 t = static_cast<f32>(std::clamp(alpha, 0.0, 1.0));

    auto view = registry.view<const sim::Transform>();
    out.reserve(view.size());

    for (const entt::entity e : view) {
        const auto& curr = view.get<const sim::Transform>(e);
        const bool is_teleported = registry.all_of<sim::Teleported>(e);
        const auto* prev = registry.try_get<sim::PrevTransform>(e);

        if (is_teleported || prev == nullptr) {
            out.emplace_back(e, InterpolatedTransform{curr.position, curr.rotation, curr.scale});
        } else {
            out.emplace_back(e, interpolate_transform(*prev, curr, false, t));
        }
    }

    if (clear_teleported) {
        registry.clear<sim::Teleported>();
    }
}

namespace {

[[nodiscard]] f32 lerp_angle_shortest(f32 a, f32 b, f32 t) noexcept {
    constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    f32 diff = std::fmod(b - a, kTwoPi);
    if (diff > kPi) diff -= kTwoPi;
    if (diff < -kPi) diff += kTwoPi;
    return a + diff * t;
}

} // namespace

CameraState interpolate_camera(const CameraState& prev, const CameraState& curr, bool teleported, f32 alpha) noexcept {
    if (teleported) return curr;
    const f32 t = std::clamp(alpha, 0.0f, 1.0f);
    return CameraState{
        glm::mix(prev.position, curr.position, t),
        lerp_angle_shortest(prev.yaw_rad, curr.yaw_rad, t),
        std::lerp(prev.pitch_rad, curr.pitch_rad, t),
        std::lerp(prev.distance, curr.distance, t),
    };
}

StepResult FixedTimestepClock::advance(f64 elapsed_seconds) noexcept {
    if (!std::isfinite(elapsed_seconds) || elapsed_seconds <= 0.0) {
        return StepResult{0u, std::clamp(accumulator_ / sim_dt_, 0.0, 1.0)};
    }
    accumulator_ += elapsed_seconds;
    const f64 max_accum = sim_dt_ * static_cast<f64>(max_catchup_);
    accumulator_ = std::min(accumulator_, max_accum);

    u32 ticks = 0u;
    while (accumulator_ >= sim_dt_ && ticks < max_catchup_) {
        accumulator_ -= sim_dt_;
        ++ticks;
    }
    return StepResult{ticks, std::clamp(accumulator_ / sim_dt_, 0.0, 1.0)};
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

} // namespace engine::client
