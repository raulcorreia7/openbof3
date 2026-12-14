#include <engine/sim/prefab.hpp>

#include <ranges>
#include <unordered_set>

namespace engine::sim {

void PrefabRegistry::register_prefab(PrefabBlueprint blueprint) {
    if (blueprint.id.empty()) return;
    prefabs_.insert_or_assign(blueprint.id, std::move(blueprint));
}

bool PrefabRegistry::has_prefab(StrId id) const noexcept {
    return prefabs_.contains(id);
}

Opt<PrefabBlueprint> PrefabRegistry::resolve(StrId id) const {
    if (!prefabs_.contains(id)) return std::nullopt;

    // Collect inheritance chain from root ancestor down to `id` (with cycle guard).
    std::vector<const PrefabBlueprint*> chain;
    std::unordered_set<StrId> visited;
    StrId cur = id;

    while (!cur.empty()) {
        if (!visited.insert(cur).second) {
            return std::nullopt; // cycle detected
        }
        const auto it = prefabs_.find(cur);
        if (it == prefabs_.end()) break;
        chain.push_back(&it->second);
        cur = it->second.parent_id;
    }

    PrefabBlueprint merged{};
    merged.id = id;
    for (auto & it : std::views::reverse(chain)) {
        const PrefabBlueprint& bp = *it;
        if (bp.transform) merged.transform = bp.transform;
        if (bp.name) merged.name = bp.name;
        for (const auto& [comp_id, bytes] : bp.dynamic_components) {
            merged.dynamic_components[comp_id] = bytes;
        }
        for (const auto& fn : bp.custom_appliers) {
            merged.custom_appliers.push_back(fn);
        }
    }
    return merged;
}

entt::entity PrefabRegistry::instantiate(entt::registry& registry, StrId prefab_id, DynamicPodStorage* dynamic_storage,
                                         const PrefabOverrides& overrides) const {
    auto resolved = resolve(prefab_id);
    if (!resolved) return entt::null;

    const entt::entity entity = registry.create();
    registry.emplace<PrefabRef>(entity, PrefabRef{prefab_id});

    if (overrides.transform) {
        registry.emplace<Transform>(entity, *overrides.transform);
    } else if (resolved->transform) {
        registry.emplace<Transform>(entity, *resolved->transform);
    }

    if (overrides.name) {
        registry.emplace<Name>(entity, *overrides.name);
    } else if (resolved->name) {
        registry.emplace<Name>(entity, *resolved->name);
    }

    for (const auto& applier : resolved->custom_appliers) {
        if (applier) applier(registry, entity);
    }

    if (dynamic_storage != nullptr) {
        for (const auto& [comp_id, bytes] : resolved->dynamic_components) {
            (void)dynamic_storage->emplace(comp_id, entity, ByteSpan{bytes.data(), bytes.size()});
        }
        for (const auto& [comp_id, bytes] : overrides.dynamic_components) {
            (void)dynamic_storage->emplace(comp_id, entity, ByteSpan{bytes.data(), bytes.size()});
        }
    }

    return entity;
}

void PrefabRegistry::clear() {
    prefabs_.clear();
}

} // namespace engine::sim
