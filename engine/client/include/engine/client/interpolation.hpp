#pragma once

// 120/144/240+ fps presentation interpolation from fixed-step 30/60 Hz simulation ticks,
// with zero warp-smear instant snap on Teleported camera/entity cuts.

#include <engine/core/types.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <entt/entity/registry.hpp>
#include <utility>
#include <vector>

namespace engine::client {

using namespace engine::types;

// Keep simulation time independent of presentation cost. Bound catch-up after a stall.
class FrameSchedule {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto interval = std::chrono::nanoseconds{16'666'667};
    static constexpr u32 catch_up_limit = 6;
    static constexpr f64 seconds = 1.0 / 60;

    explicit FrameSchedule(Clock::time_point start, std::chrono::nanoseconds period = interval)
        : next_(start), period_(period.count() > 0 ? period : interval) {}
    [[nodiscard]] Clock::time_point deadline() const noexcept { return next_; }

    [[nodiscard]] std::chrono::nanoseconds sleep_duration(Clock::time_point now) const noexcept {
        return now < next_ ? (next_ - now) : std::chrono::nanoseconds{0};
    }

    [[nodiscard]] u32 advance(Clock::time_point now) noexcept {
        if (now < next_) return 0;
        const auto behind = (now - next_) / period_;
        if (std::cmp_greater_equal(behind, catch_up_limit)) {
            next_ = now + period_;
            return catch_up_limit;
        }
        next_ += period_ * (1 + behind);
        return static_cast<u32>(1 + behind);
    }

private:
    Clock::time_point next_;
    std::chrono::nanoseconds period_;
};

struct InterpolatedTransform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

// Captures current Transform into PrevTransform before running a fixed simulation step.
void capture_prev_transforms(entt::registry& registry);

// Interpolates between PrevTransform and Transform at alpha in [0, 1].
// If `teleported` is true, snaps immediately to `curr` with zero intermediate warp-smear.
[[nodiscard]] InterpolatedTransform interpolate_transform(const sim::PrevTransform& prev, const sim::Transform& curr,
                                                          bool teleported, f32 alpha) noexcept;

// Produces interpolated presentation transforms for all entities with Transform.
// Clears Teleported tags after snapshotting when `clear_teleported` is true.
void present_interpolated(entt::registry& registry, f64 alpha,
                          std::vector<std::pair<entt::entity, InterpolatedTransform>>& out,
                          bool clear_teleported = true);

// Camera pose for decoupled high-Hz presentation interpolation.
struct CameraState {
    Vec3 position{0.0f, 0.0f, 0.0f};
    f32 yaw_rad = 0.0f;
    f32 pitch_rad = 0.0f;
    f32 distance = 1.0f;
    Vec3 pan_offset{0.0f, 0.0f, 0.0f};
};

// Shortest-arc angular + linear camera interpolation; snaps immediately when teleported.
[[nodiscard]] CameraState interpolate_camera(const CameraState& prev, const CameraState& curr, bool teleported,
                                             f32 alpha) noexcept;

inline constexpr f32 kMinAspectRatio = 4.0f / 3.0f;
inline constexpr f32 kBaseAspectRatio = 16.0f / 9.0f;
inline constexpr f32 kMaxAspectRatio = 32.0f / 9.0f;

// Hor+ projection parameters across 4:3..32:9 viewports with aspect-scaled guard-band margins.
// Margins are fractional extensions applied to the horizontal and vertical frustum half-slopes.
struct UltrawideProjection {
    f32 aspect_ratio = kBaseAspectRatio;
    f32 vertical_fov_rad = 1.0f;
    f32 horizontal_fov_rad = 1.0f;
    f32 guard_band_margin_x = 0.1f;
    f32 guard_band_margin_y = 0.1f;
};

// Computes a Hor+ projection keeping vertical FOV constant while widening horizontal FOV and
// scaling guard_band_margin_x upward for aspects wider than kBaseAspectRatio to avoid edge popping.
[[nodiscard]] UltrawideProjection compute_ultrawide_projection(u32 viewport_w, u32 viewport_h,
                                                               f32 base_vertical_fov_rad,
                                                               f32 base_guard_band = 0.1f) noexcept;

// Tests a sphere in right-handed view space (-Z forward) against the frustum expanded by the
// projection's guard_band_margin_x and guard_band_margin_y.
[[nodiscard]] bool is_sphere_visible_ultrawide(const UltrawideProjection& proj, Vec3 view_space_pos, f32 radius,
                                               f32 near_z = 0.05f, f32 far_z = 1000.0f) noexcept;

// Decoupled fixed-timestep simulation accumulator with normalized presentation alpha in [0, 1].
struct StepResult {
    u32 sim_ticks = 0u;
    f64 alpha = 0.0;
};

class FixedTimestepClock {
public:
    explicit FixedTimestepClock(f64 sim_dt_seconds = FrameSchedule::seconds,
                                u32 max_catchup = FrameSchedule::catch_up_limit) noexcept
        : sim_dt_((std::isfinite(sim_dt_seconds) && sim_dt_seconds > 0.0) ? sim_dt_seconds : FrameSchedule::seconds),
          max_catchup_(max_catchup > 0u ? max_catchup : 1u) {}

    [[nodiscard]] StepResult advance(f64 elapsed_seconds) noexcept;
    void reset() noexcept { accumulator_ = 0.0; }
    [[nodiscard]] f64 sim_dt() const noexcept { return sim_dt_; }
    [[nodiscard]] f64 alpha() const noexcept {
        if (!std::isfinite(sim_dt_) || sim_dt_ <= 0.0 || !std::isfinite(accumulator_)) {
            return 0.0;
        }
        return std::clamp(accumulator_ / sim_dt_, 0.0, 1.0);
    }

private:
    f64 sim_dt_;
    u32 max_catchup_;
    f64 accumulator_ = 0.0;
};

// Lock-free late-latch input buffer: captures freshest platform input right before tick/present
// when enabled; cleanly bypassed in deterministic/vanilla modes.
class LateLatchInput {
public:
    void publish(u32 held_mask, u32 pressed_mask, f32 move_x = 0.0f, f32 move_y = 0.0f) noexcept;
    [[nodiscard]] sim::InputSnapshot latch(bool enabled, sim::InputSnapshot deterministic_fallback) noexcept;
    void clear() noexcept;

private:
    std::atomic<u32> held_{0u};
    std::atomic<u32> pressed_accum_{0u};
    std::atomic<f32> move_x_{0.0f};
    std::atomic<f32> move_y_{0.0f};
};

} // namespace engine::client
