#pragma once

// Parent/child entity hierarchy helpers and topological WorldTransform propagation.

#include <engine/sim/components.hpp>

#include <entt/entity/registry.hpp>

namespace engine::sim {

// Attaches `child` under `parent`, rejecting invalid entities, self-parenting, and cycles.
// Updates Parent::depth recursively across the attached subtree.
[[nodiscard]] bool attach_child(entt::registry& registry, entt::entity child, entt::entity parent);

// Detaches `child` from its current parent (if any) and updates descendant depths.
void detach_child(entt::registry& registry, entt::entity child);

// Destroys `root` and all of its descendants cleanly (detaching from parent first).
void destroy_subtree(entt::registry& registry, entt::entity root);

// Computes cache-linear parent-before-child WorldTransform matrices using sorted Parent depth.
void propagate_transforms(entt::registry& registry);

} // namespace engine::sim
