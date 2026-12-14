#pragma once

// Immutable component blueprints with parent prefab inheritance and per-instance overrides.

#include <engine/sim/components.hpp>
#include <engine/sim/reflection.hpp>

#include <entt/entity/registry.hpp>

#include <functional>
#include <unordered_map>
#include <vector>

namespace engine::sim {

struct PrefabBlueprint {
    StrId id{};
    StrId parent_id{};
    Opt<Transform> transform;
    Opt<Name> name;
    std::unordered_map<StrId, std::vector<byte>> dynamic_components;
    std::vector<std::function<void(entt::registry&, entt::entity)>> custom_appliers;
};

struct PrefabOverrides {
    Opt<Transform> transform;
    Opt<Name> name;
    std::unordered_map<StrId, std::vector<byte>> dynamic_components;
};

class PrefabRegistry {
public:
    PrefabRegistry() = default;

    void register_prefab(PrefabBlueprint blueprint);
    [[nodiscard]] bool has_prefab(StrId id) const noexcept;
    [[nodiscard]] Opt<PrefabBlueprint> resolve(StrId id) const;

    [[nodiscard]] entt::entity instantiate(entt::registry& registry, StrId prefab_id,
                                           DynamicPodStorage* dynamic_storage = nullptr,
                                           const PrefabOverrides& overrides = {}) const;

    void clear();

private:
    std::unordered_map<StrId, PrefabBlueprint> prefabs_;
};

} // namespace engine::sim
