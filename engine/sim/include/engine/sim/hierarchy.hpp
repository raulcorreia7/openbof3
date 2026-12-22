#pragma once

// Parent/child entity hierarchy helpers and topological WorldTransform propagation.

#include <engine/sim/components.hpp>

#include <entt/entity/registry.hpp>

namespace sim {

// Per-registry hierarchy sort-dirty state stored in registry.ctx().
struct HierarchyState {
    bool sort_dirty = true;
};

// Marks the registry's HierarchyState as needing a depth sort before propagation.
void MarkHierarchyDirty(entt::registry& registry, entt::entity = entt::null);

// Records that Parent construct/update/destroy signals keep HierarchyState::sort_dirty up to date.
void EnableHierarchySignalTracking(entt::registry& registry);

// Unlinks `entity` from its parent and siblings during destruction without removing components.
void UnlinkHierarchyChild(entt::registry& registry, entt::entity entity);

// Attaches `child` under `parent`, rejecting invalid entities, self-parenting, and cycles.
// Updates Parent::depth recursively across the attached subtree.
[[nodiscard]] bool AttachChild(entt::registry& registry, entt::entity child, entt::entity parent);

// Detaches `child` from its current parent (if any) and updates descendant depths.
void DetachChild(entt::registry& registry, entt::entity child);

// Destroys `root` and all of its descendants cleanly (detaching from parent first).
void DestroySubtree(entt::registry& registry, entt::entity root);

// Computes cache-linear parent-before-child WorldTransform matrices using sorted Parent depth.
void PropagateTransforms(entt::registry& registry);

} // namespace sim
