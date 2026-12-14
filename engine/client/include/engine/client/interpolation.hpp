#pragma once

// 120/144/240+ fps presentation interpolation from fixed-step 30/60 Hz simulation ticks,
// with zero warp-smear instant snap on Teleported camera/entity cuts.

#include <engine/core/types.hpp>
#include <engine/sim/components.hpp>

#include <entt/entity/registry.hpp>

#include <utility>
#include <vector>

namespace engine::client {

using namespace engine::types;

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
