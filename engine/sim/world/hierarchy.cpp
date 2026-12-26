#include <engine/sim/hierarchy.hpp>

#include <vector>

namespace sim {

namespace {

struct HierarchySignalsBound {};

[[nodiscard]] bool IsParentPoolSorted(const ComponentPool<Parent>& parent_pool) noexcept {
    u32 prev_depth = 0u;
    for (const auto [_, p] : parent_pool.each()) {
        if (p.depth < prev_depth) return false;
        prev_depth = p.depth;
    }
    return true;
}

void WriteWorldTransform(EntityStore& registry, Entity entity, const Mat4& matrix) {
    registry.emplace_or_replace<WorldTransform>(entity, WorldTransform{matrix});
}

[[nodiscard]] bool IsAncestorOf(const EntityStore& registry, Entity candidate_ancestor, Entity node) {
    Entity cur = node;
    while (cur != kNullEntity && registry.valid(cur)) {
        if (cur == candidate_ancestor) return true;
        const auto* p = registry.try_get<Parent>(cur);
        cur = p != nullptr ? p->parent : kNullEntity;
    }
    return false;
}

void UpdateSubtreeDepths(EntityStore& registry, Entity root, u32 root_depth) {
    std::vector<std::pair<Entity, u32>> stack;
    stack.emplace_back(root, root_depth);

    while (!stack.empty()) {
        const auto [entity, depth] = stack.back();
        stack.pop_back();

        if (auto* p = registry.try_get<Parent>(entity)) {
            p->depth = depth;
        }

        if (const auto* ch = registry.try_get<Children>(entity)) {
            Entity child = ch->first_child;
            while (child != kNullEntity && registry.valid(child)) {
                stack.emplace_back(child, depth + 1u);
                const auto* child_links = registry.try_get<Children>(child);
                child = child_links != nullptr ? child_links->next_sibling : kNullEntity;
            }
        }
    }
}

[[nodiscard]] Mat4 ComposeTrs(const Transform& t) noexcept {
    return math::ComposeTrs(t.position, t.rotation, t.scale);
}

void UnlinkChildSiblings(EntityStore& registry, Entity child, Entity parent, Children& child_links) {
    const Entity prev = child_links.prev_sibling;
    const Entity next = child_links.next_sibling;

    if (prev != kNullEntity && registry.valid(prev)) {
        if (auto* prev_links = registry.try_get<Children>(prev)) {
            prev_links->next_sibling = next;
        }
    } else if (parent != kNullEntity && registry.valid(parent)) {
        if (auto* parent_children = registry.try_get<Children>(parent);
            parent_children && (parent_children->first_child == child)) {
            parent_children->first_child = next;
        }
    }

    if (next != kNullEntity && registry.valid(next)) {
        if (auto* next_links = registry.try_get<Children>(next)) {
            next_links->prev_sibling = prev;
        }
    }

    child_links.prev_sibling = kNullEntity;
    child_links.next_sibling = kNullEntity;
}

void DecrementParentChildCount(EntityStore& registry, Entity parent) {
    if (parent == kNullEntity || !registry.valid(parent)) return;
    if (auto* parent_children = registry.try_get<Children>(parent); parent_children && (parent_children->count > 0)) {
        --parent_children->count;
    }
}

} // namespace

void MarkHierarchyDirty(EntityStore& registry, Entity) {
    if (auto* state = registry.ctx().find<HierarchyState>()) {
        state->sort_dirty = true;
    } else {
        registry.ctx().emplace<HierarchyState>(HierarchyState{true});
    }
}

void EnableHierarchySignalTracking(EntityStore& registry) {
    if (registry.ctx().find<HierarchyState>() == nullptr) {
        registry.ctx().emplace<HierarchyState>(HierarchyState{true});
    }
    if (registry.ctx().find<HierarchySignalsBound>() == nullptr) {
        registry.ctx().emplace<HierarchySignalsBound>();
    }
}

void UnlinkHierarchyChild(EntityStore& registry, Entity entity) {
    const auto* p = registry.try_get<Parent>(entity);
    if (p == nullptr) return;
    if (auto* child_links = registry.try_get<Children>(entity)) {
        UnlinkChildSiblings(registry, entity, p->parent, *child_links);
    }
    DecrementParentChildCount(registry, p->parent);
    MarkHierarchyDirty(registry);
}

bool AttachChild(EntityStore& registry, Entity child, Entity parent) {
    if (!registry.valid(child) || !registry.valid(parent)) return false;
    if (child == parent) return false;
    if (IsAncestorOf(registry, child, parent)) return false;

    DetachChild(registry, child);

    const auto* parent_comp = registry.try_get<Parent>(parent);
    const u32 parent_depth = parent_comp != nullptr ? parent_comp->depth : 0u;
    const u32 child_depth = parent_depth + 1u;

    registry.emplace_or_replace<Parent>(child, Parent{parent, child_depth});

    auto& parent_children = registry.get_or_emplace<Children>(parent);
    auto& child_links = registry.get_or_emplace<Children>(child);

    const Entity prev_first = parent_children.first_child;
    child_links.prev_sibling = kNullEntity;
    child_links.next_sibling = prev_first;
    if (prev_first != kNullEntity && registry.valid(prev_first)) {
        registry.get_or_emplace<Children>(prev_first).prev_sibling = child;
    }
    parent_children.first_child = child;
    ++parent_children.count;

    UpdateSubtreeDepths(registry, child, child_depth);
    MarkHierarchyDirty(registry);
    return true;
}

void DetachChild(EntityStore& registry, Entity child) {
    if (!registry.valid(child)) return;
    const auto* p = registry.try_get<Parent>(child);
    if (p == nullptr) return;

    const Entity parent = p->parent;
    if (auto* child_links = registry.try_get<Children>(child)) {
        UnlinkChildSiblings(registry, child, parent, *child_links);
    }

    DecrementParentChildCount(registry, parent);

    registry.remove<Parent>(child);
    UpdateSubtreeDepths(registry, child, 0u);
    MarkHierarchyDirty(registry);
}

void DestroySubtree(EntityStore& registry, Entity root) {
    if (!registry.valid(root)) return;

    DetachChild(registry, root);

    std::vector<Entity> to_destroy;
    std::vector<Entity> stack;
    stack.push_back(root);

    while (!stack.empty()) {
        const Entity cur = stack.back();
        stack.pop_back();
        if (!registry.valid(cur)) continue;
        to_destroy.push_back(cur);

        if (const auto* ch = registry.try_get<Children>(cur)) {
            Entity child = ch->first_child;
            while (child != kNullEntity && registry.valid(child)) {
                stack.push_back(child);
                const auto* child_links = registry.try_get<Children>(child);
                child = child_links != nullptr ? child_links->next_sibling : kNullEntity;
            }
        }
    }

    // Destroy leaves before parents.
    if (!to_destroy.empty()) {
        registry.destroy(to_destroy.rbegin(), to_destroy.rend());
    }
}

void PropagateTransforms(EntityStore& registry) {
    // 1. Update all root transforms (entities with Transform and no Parent).
    auto roots = registry.view<const Transform>(kExclude<Parent>);
    for (const auto [entity, local] : roots.each()) {
        WriteWorldTransform(registry, entity, ComposeTrs(local));
    }

    auto& parent_pool = registry.storage<Parent>();
    auto* state = registry.ctx().find<HierarchyState>();
    if (parent_pool.empty()) {
        if (state != nullptr) state->sort_dirty = false;
        return;
    }

    // 2. Sort Parent pool by ascending depth only when dirty (or verify order on standalone stores).
    const bool signals_bound = registry.ctx().find<HierarchySignalsBound>() != nullptr;
    const bool needs_sort = state == nullptr
                                ? !IsParentPoolSorted(parent_pool)
                                : (state->sort_dirty || (!signals_bound && !IsParentPoolSorted(parent_pool)));
    if (needs_sort) {
        registry.sort<Parent>([](const Parent& a, const Parent& b) noexcept { return a.depth < b.depth; });
    }
    if (state != nullptr) {
        state->sort_dirty = false;
    }

    // 3. Walk Parent+Transform in Parent's sorted depth order.
    auto& worlds = registry.storage<WorldTransform>();
    auto parent_view = registry.view<const Parent, const Transform>();
    parent_view.use<const Parent>();
    for (const auto [entity, p, local] : parent_view.each()) {
        Mat4 parent_world{1.0f};
        if (p.parent != kNullEntity && worlds.contains(p.parent)) {
            parent_world = worlds.get(p.parent).matrix;
        }
        WriteWorldTransform(registry, entity, parent_world * ComposeTrs(local));
    }
}

} // namespace sim
