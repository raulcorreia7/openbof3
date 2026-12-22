#include <engine/sim/hierarchy.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <vector>

namespace sim {

namespace {

struct HierarchySignalsBound {};

[[nodiscard]] bool is_parent_pool_sorted(const entt::registry::storage_for_type<Parent>& parent_pool) noexcept {
    u32 prev_depth = 0u;
    for (const auto [_, p] : parent_pool.each()) {
        if (p.depth < prev_depth) return false;
        prev_depth = p.depth;
    }
    return true;
}

void write_world_transform(entt::registry::storage_for_type<WorldTransform>& worlds, entt::entity entity,
                           const Mat4& matrix) {
    if (worlds.contains(entity)) {
        worlds.get(entity).matrix = matrix;
    } else {
        worlds.emplace(entity, WorldTransform{matrix});
    }
}

[[nodiscard]] bool is_ancestor_of(const entt::registry& registry, entt::entity candidate_ancestor, entt::entity node) {
    entt::entity cur = node;
    while (cur != entt::null && registry.valid(cur)) {
        if (cur == candidate_ancestor) return true;
        const auto* p = registry.try_get<Parent>(cur);
        cur = p != nullptr ? p->parent : entt::null;
    }
    return false;
}

void update_subtree_depths(entt::registry& registry, entt::entity root, u32 root_depth) {
    std::vector<std::pair<entt::entity, u32>> stack;
    stack.emplace_back(root, root_depth);

    while (!stack.empty()) {
        const auto [entity, depth] = stack.back();
        stack.pop_back();

        if (auto* p = registry.try_get<Parent>(entity)) {
            p->depth = depth;
        }

        if (const auto* ch = registry.try_get<Children>(entity)) {
            entt::entity child = ch->first_child;
            while (child != entt::null && registry.valid(child)) {
                stack.emplace_back(child, depth + 1u);
                const auto* child_links = registry.try_get<Children>(child);
                child = child_links != nullptr ? child_links->next_sibling : entt::null;
            }
        }
    }
}

[[nodiscard]] Mat4 compose_trs(const Transform& t) noexcept {
    Mat4 m{1.0f};
    m = glm::translate(m, t.position);
    m *= glm::mat4_cast(t.rotation);
    m = glm::scale(m, t.scale);
    return m;
}

void unlink_child_siblings(entt::registry& registry, entt::entity child, entt::entity parent, Children& child_links) {
    const entt::entity prev = child_links.prev_sibling;
    const entt::entity next = child_links.next_sibling;

    if (prev != entt::null && registry.valid(prev)) {
        if (auto* prev_links = registry.try_get<Children>(prev)) {
            prev_links->next_sibling = next;
        }
    } else if (parent != entt::null && registry.valid(parent)) {
        if (auto* parent_children = registry.try_get<Children>(parent);
            parent_children && (parent_children->first_child == child)) {
            parent_children->first_child = next;
        }
    }

    if (next != entt::null && registry.valid(next)) {
        if (auto* next_links = registry.try_get<Children>(next)) {
            next_links->prev_sibling = prev;
        }
    }

    child_links.prev_sibling = entt::null;
    child_links.next_sibling = entt::null;
}

void decrement_parent_child_count(entt::registry& registry, entt::entity parent) {
    if (parent == entt::null || !registry.valid(parent)) return;
    if (auto* parent_children = registry.try_get<Children>(parent); parent_children && (parent_children->count > 0)) {
        --parent_children->count;
    }
}

} // namespace

void mark_hierarchy_dirty(entt::registry& registry, entt::entity) {
    if (auto* state = registry.ctx().find<HierarchyState>()) {
        state->sort_dirty = true;
    } else {
        registry.ctx().emplace<HierarchyState>(HierarchyState{true});
    }
}

void enable_hierarchy_signal_tracking(entt::registry& registry) {
    if (registry.ctx().find<HierarchyState>() == nullptr) {
        registry.ctx().emplace<HierarchyState>(HierarchyState{true});
    }
    if (registry.ctx().find<HierarchySignalsBound>() == nullptr) {
        registry.ctx().emplace<HierarchySignalsBound>();
    }
}

void unlink_hierarchy_child(entt::registry& registry, entt::entity entity) {
    const auto* p = registry.try_get<Parent>(entity);
    if (p == nullptr) return;
    if (auto* child_links = registry.try_get<Children>(entity)) {
        unlink_child_siblings(registry, entity, p->parent, *child_links);
    }
    decrement_parent_child_count(registry, p->parent);
    mark_hierarchy_dirty(registry);
}

bool attach_child(entt::registry& registry, entt::entity child, entt::entity parent) {
    if (!registry.valid(child) || !registry.valid(parent)) return false;
    if (child == parent) return false;
    if (is_ancestor_of(registry, child, parent)) return false;

    detach_child(registry, child);

    const auto* parent_comp = registry.try_get<Parent>(parent);
    const u32 parent_depth = parent_comp != nullptr ? parent_comp->depth : 0u;
    const u32 child_depth = parent_depth + 1u;

    registry.emplace_or_replace<Parent>(child, Parent{parent, child_depth});

    auto& parent_children = registry.get_or_emplace<Children>(parent);
    auto& child_links = registry.get_or_emplace<Children>(child);

    const entt::entity prev_first = parent_children.first_child;
    child_links.prev_sibling = entt::null;
    child_links.next_sibling = prev_first;
    if (prev_first != entt::null && registry.valid(prev_first)) {
        registry.get_or_emplace<Children>(prev_first).prev_sibling = child;
    }
    parent_children.first_child = child;
    ++parent_children.count;

    update_subtree_depths(registry, child, child_depth);
    mark_hierarchy_dirty(registry);
    return true;
}

void detach_child(entt::registry& registry, entt::entity child) {
    if (!registry.valid(child)) return;
    const auto* p = registry.try_get<Parent>(child);
    if (p == nullptr) return;

    const entt::entity parent = p->parent;
    if (auto* child_links = registry.try_get<Children>(child)) {
        unlink_child_siblings(registry, child, parent, *child_links);
    }

    decrement_parent_child_count(registry, parent);

    registry.remove<Parent>(child);
    update_subtree_depths(registry, child, 0u);
    mark_hierarchy_dirty(registry);
}

void destroy_subtree(entt::registry& registry, entt::entity root) {
    if (!registry.valid(root)) return;

    detach_child(registry, root);

    std::vector<entt::entity> to_destroy;
    std::vector<entt::entity> stack;
    stack.push_back(root);

    while (!stack.empty()) {
        const entt::entity cur = stack.back();
        stack.pop_back();
        if (!registry.valid(cur)) continue;
        to_destroy.push_back(cur);

        if (const auto* ch = registry.try_get<Children>(cur)) {
            entt::entity child = ch->first_child;
            while (child != entt::null && registry.valid(child)) {
                stack.push_back(child);
                const auto* child_links = registry.try_get<Children>(child);
                child = child_links != nullptr ? child_links->next_sibling : entt::null;
            }
        }
    }

    // Destroy leaves before parents via EnTT 4.0 range destroy.
    if (!to_destroy.empty()) {
        registry.destroy(to_destroy.rbegin(), to_destroy.rend());
    }
}

void propagate_transforms(entt::registry& registry) {
    auto& worlds = registry.storage<WorldTransform>();

    // 1. Update all root transforms (entities with Transform and no Parent).
    auto roots = registry.view<const Transform>(entt::exclude<Parent>);
    for (const auto [entity, local] : roots.each()) {
        write_world_transform(worlds, entity, compose_trs(local));
    }

    auto& parent_pool = registry.storage<Parent>();
    auto* state = registry.ctx().find<HierarchyState>();
    if (parent_pool.empty()) {
        if (state != nullptr) state->sort_dirty = false;
        return;
    }

    // 2. Sort Parent pool by ascending depth only when dirty (or verify order on standalone registries).
    const bool signals_bound = registry.ctx().find<HierarchySignalsBound>() != nullptr;
    const bool needs_sort = state == nullptr
                                ? !is_parent_pool_sorted(parent_pool)
                                : (state->sort_dirty || (!signals_bound && !is_parent_pool_sorted(parent_pool)));
    if (needs_sort) {
        registry.sort<Parent>([](const Parent& a, const Parent& b) noexcept { return a.depth < b.depth; });
    }
    if (state != nullptr) {
        state->sort_dirty = false;
    }

    // 3. Walk Parent+Transform in Parent's sorted depth order.
    auto parent_view = registry.view<const Parent, const Transform>();
    parent_view.use<const Parent>();
    for (const auto [entity, p, local] : parent_view.each()) {
        Mat4 parent_world{1.0f};
        if (p.parent != entt::null && worlds.contains(p.parent)) {
            parent_world = worlds.get(p.parent).matrix;
        }
        write_world_transform(worlds, entity, parent_world * compose_trs(local));
    }
}

} // namespace sim
