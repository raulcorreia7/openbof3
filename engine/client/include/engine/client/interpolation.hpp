#pragma once

// 120/144/240+ fps presentation interpolation from fixed-step 30/60 Hz simulation ticks,
// with zero warp-smear instant snap on Teleported camera/entity cuts.

#include <engine/core/types.hpp>
#include <engine/sim/components.hpp>

#include <chrono>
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

    [[nodiscard]] u32 advance(Clock::time_point now) noexcept {
        if (now < next_) return 0;
        const auto behind = (now - next_) / period_;
        if (behind >= catch_up_limit) {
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

} // namespace engine::client
