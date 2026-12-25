#pragma once

// 60..360+ Hz presentation interpolation from fixed-step 30/60 Hz simulation ticks,
// with zero-allocation FrameArena MutSpan snapshots, true SE(3) spherical orbit-arc
// quaternion SLERP around camera target, instant snap on Teleported/cut_epoch cuts,
// and discrete sprite cel flips.

#include <engine/core/math.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <entt/entity/registry.hpp>
#include <utility>

namespace client {

using namespace core;

// Keep simulation time independent of presentation cost. Bound catch-up after a stall.
class FrameSchedule {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto kInterval = std::chrono::nanoseconds{16'666'667};
    static constexpr u32 kCatchUpLimit = 6;
    static constexpr f64 kSeconds = 1.0 / 60;

    explicit FrameSchedule(Clock::time_point start, std::chrono::nanoseconds period = kInterval)
        : m_next(start), m_period(period.count() > 0 ? period : kInterval) {}
    [[nodiscard]] Clock::time_point Deadline() const noexcept { return m_next; }

    [[nodiscard]] std::chrono::nanoseconds SleepDuration(Clock::time_point now) const noexcept {
        return now < m_next ? (m_next - now) : std::chrono::nanoseconds{0};
    }

    [[nodiscard]] u32 Advance(Clock::time_point now) noexcept {
        if (now < m_next) return 0;
        const auto behind = (now - m_next) / m_period;
        if (std::cmp_greater_equal(behind, kCatchUpLimit)) {
            m_next = now + m_period;
            return kCatchUpLimit;
        }
        m_next += m_period * (1 + behind);
        return static_cast<u32>(1 + behind);
    }

private:
    Clock::time_point m_next;
    std::chrono::nanoseconds m_period;
};

struct InterpolatedTransform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

using PresentedTransformEntry = std::pair<entt::entity, InterpolatedTransform>;

// Captures current Transform into PrevTransform before running a fixed simulation step.
void CapturePrevTransforms(entt::registry& registry);

// Interpolates between PrevTransform and Transform at alpha in [0, 1].
// If `teleported` is true, snaps immediately to `curr` with zero intermediate warp-smear.
[[nodiscard]] InterpolatedTransform InterpolateTransform(const sim::PrevTransform& prev, const sim::Transform& curr,
                                                         bool teleported, f32 alpha) noexcept;

// Produces interpolated presentation transforms into a FrameArena/VirtualArena-allocated MutSpan
// (zero std::vector heap churn). Clears Teleported tags after snapshotting when `clear_teleported` is true.
[[nodiscard]] MutSpan<PresentedTransformEntry>
PresentInterpolated(entt::registry& registry, f64 alpha, core::VirtualArena& arena, bool clear_teleported = true);

// Overload writing into a caller-provided MutSpan, returning the written prefix subspan.
[[nodiscard]] MutSpan<PresentedTransformEntry> PresentInterpolated(entt::registry& registry, f64 alpha,
                                                                   MutSpan<PresentedTransformEntry> out,
                                                                   bool clear_teleported = true);

// Camera pose for decoupled high-Hz presentation interpolation.
// When `use_orbit_se3` is true, InterpolateCamera performs true SE(3) spherical orbit-arc
// quaternion SLERP around `target` (preserving constant orbit radius with zero chord shrinkage).
// Any change in `cut_epoch` snaps immediately to `curr`.
struct CameraState {
    Vec3 position{0.0f, 0.0f, 0.0f};
    f32 yaw_rad = 0.0f;
    f32 pitch_rad = 0.0f;
    f32 distance = 1.0f;
    Vec3 pan_offset{0.0f, 0.0f, 0.0f};
    Vec3 target{0.0f, 0.0f, 0.0f};
    Quat orientation{1.0f, 0.0f, 0.0f, 0.0f};
    u32 cut_epoch = 0u;
    bool use_orbit_se3 = false;
};

// Shortest-arc angular + SE(3) spherical orbit-arc camera interpolation;
// snaps immediately when `teleported` is true or `prev.cut_epoch != curr.cut_epoch`.
[[nodiscard]] CameraState InterpolateCamera(const CameraState& prev, const CameraState& curr, bool teleported,
                                            f32 alpha) noexcept;

// Sprite presentation pose with smooth spatial interpolation and discrete cel flips.
struct SpriteCelState {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec2 scale{1.0f, 1.0f};
    u32 cel_index = 0u;
    bool flip_x = false;
    bool flip_y = false;
    u32 cut_epoch = 0u;
};

// Interpolates sprite position/scale smoothly while flipping cel_index and flip flags discretely.
// Snaps immediately on `teleported` or `prev.cut_epoch != curr.cut_epoch`.
[[nodiscard]] SpriteCelState InterpolateSpriteCel(const SpriteCelState& prev, const SpriteCelState& curr,
                                                  bool teleported, f32 alpha) noexcept;

inline constexpr f32 kBaseAspectRatio = 16.0f / 9.0f;
inline constexpr f32 kDefaultGuardBandMargin = 0.1f;
inline constexpr f32 kDefaultCullNearZ = 0.05f;
inline constexpr f32 kDefaultCullFarZ = 1000.0f;

// Hor+ projection parameters for any positive finite viewport aspect ratio.
// Guard-band margins are fractional extensions applied to frustum half-slopes,
// so horizontal world-space margin scales naturally with aspect ratio.
struct ViewportProjection {
    f32 aspect_ratio = kBaseAspectRatio;
    f32 vertical_fov_rad = 1.0f;
    f32 horizontal_fov_rad = 1.0f;
    f32 guard_band_margin_x = kDefaultGuardBandMargin;
    f32 guard_band_margin_y = kDefaultGuardBandMargin;
};

// Computes a Hor+ projection keeping vertical FOV constant across all positive finite
// aspects (portrait, square, standard, wide, ultrawide, and arbitrary resize).
// Zero or non-finite dimensions fall back to kBaseAspectRatio.
[[nodiscard]] ViewportProjection ComputeViewportProjection(u32 viewport_w, u32 viewport_h, f32 base_vertical_fov_rad,
                                                           f32 guard_band = kDefaultGuardBandMargin) noexcept;

// Tests a sphere in right-handed view space (-Z forward) against the frustum expanded
// by guard_band_margin_x and guard_band_margin_y.
[[nodiscard]] bool IsSphereVisible(const ViewportProjection& proj, Vec3 view_space_pos, f32 radius,
                                   f32 near_z = kDefaultCullNearZ, f32 far_z = kDefaultCullFarZ) noexcept;

// Decoupled fixed-timestep simulation accumulator with normalized presentation alpha in [0, 1].
struct StepResult {
    u32 sim_ticks = 0u;
    f64 alpha = 0.0;
};

class FixedTimestepClock {
public:
    explicit FixedTimestepClock(f64 sim_dt_seconds = FrameSchedule::kSeconds,
                                u32 max_catchup = FrameSchedule::kCatchUpLimit) noexcept
        : m_sim_dt((std::isfinite(sim_dt_seconds) && sim_dt_seconds > 0.0) ? sim_dt_seconds : FrameSchedule::kSeconds),
          m_max_catchup(max_catchup > 0u ? max_catchup : 1u) {}

    [[nodiscard]] StepResult Advance(f64 elapsed_seconds) noexcept;
    void Reset() noexcept { m_accumulator = 0.0; }
    [[nodiscard]] f64 SimDt() const noexcept { return m_sim_dt; }
    [[nodiscard]] f64 Alpha() const noexcept {
        if (!std::isfinite(m_sim_dt) || m_sim_dt <= 0.0 || !std::isfinite(m_accumulator)) {
            return 0.0;
        }
        return std::clamp(m_accumulator / m_sim_dt, 0.0, 1.0);
    }

private:
    f64 m_sim_dt;
    u32 m_max_catchup;
    f64 m_accumulator = 0.0;
};

// Lock-free late-latch input buffer: captures freshest platform input right before tick/present
// when enabled; cleanly bypassed in deterministic/vanilla modes.
class LateLatchInput {
public:
    void Publish(u32 held_mask, u32 pressed_mask, f32 move_x = 0.0f, f32 move_y = 0.0f) noexcept;
    [[nodiscard]] sim::InputSnapshot Latch(bool enabled, sim::InputSnapshot deterministic_fallback) noexcept;
    void clear() noexcept;

private:
    std::atomic<u32> m_held{0u};
    std::atomic<u32> m_pressed_accum{0u};
    std::atomic<f32> m_move_x{0.0f};
    std::atomic<f32> m_move_y{0.0f};
};

} // namespace client
