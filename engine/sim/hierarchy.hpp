#pragma once

// Parent/child entity hierarchy helpers and topological WorldTransform propagation.

#include <engine/sim/components.hpp>

namespace sim {

// Per-registry hierarchy sort-dirty state stored in registry.ctx().
struct HierarchyState {
    bool sort_dirty = true;
};

// Marks the store's HierarchyState as needing a depth sort before propagation.
void MarkHierarchyDirty(EntityStore& registry, Entity = kNullEntity);

// Records that Parent construct/update/destroy signals keep HierarchyState::sort_dirty up to date.
void EnableHierarchySignalTracking(EntityStore& registry);

// Unlinks `entity` from its parent and siblings during destruction without removing components.
void UnlinkHierarchyChild(EntityStore& registry, Entity entity);

// Attaches `child` under `parent`, rejecting invalid entities, self-parenting, and cycles.
// Updates Parent::depth recursively across the attached subtree.
[[nodiscard]] bool AttachChild(EntityStore& registry, Entity child, Entity parent);

// Detaches `child` from its current parent (if any) and updates descendant depths.
void DetachChild(EntityStore& registry, Entity child);

// Destroys `root` and all of its descendants cleanly (detaching from parent first).
void DestroySubtree(EntityStore& registry, Entity root);

// Computes cache-linear parent-before-child WorldTransform matrices using sorted Parent depth.
void PropagateTransforms(EntityStore& registry);

} // namespace sim
