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
void mark_hierarchy_dirty(entt::registry& registry, entt::entity = entt::null);

// Records that Parent construct/update/destroy signals keep HierarchyState::sort_dirty up to date.
void enable_hierarchy_signal_tracking(entt::registry& registry);

// Unlinks `entity` from its parent and siblings during destruction without removing components.
void unlink_hierarchy_child(entt::registry& registry, entt::entity entity);

// Attaches `child` under `parent`, rejecting invalid entities, self-parenting, and cycles.
// Updates Parent::depth recursively across the attached subtree.
[[nodiscard]] bool attach_child(entt::registry& registry, entt::entity child, entt::entity parent);

// Detaches `child` from its current parent (if any) and updates descendant depths.
void detach_child(entt::registry& registry, entt::entity child);

// Destroys `root` and all of its descendants cleanly (detaching from parent first).
void destroy_subtree(entt::registry& registry, entt::entity root);

// Computes cache-linear parent-before-child WorldTransform matrices using sorted Parent depth.
void propagate_transforms(entt::registry& registry);

} // namespace sim
