#pragma once

// Immutable component blueprints with parent prefab inheritance and per-instance overrides.

#include <engine/sim/components.hpp>
#include <engine/sim/reflection.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <vector>

namespace sim {

struct PrefabBlueprint {
    StrID id{};
    StrID parent_id{};
    Opt<Transform> transform;
    Opt<Name> name;
    ankerl::unordered_dense::map<StrID, std::vector<byte>> dynamic_components;
    std::vector<std::function<void(EntityStore&, Entity)>> custom_appliers;
};

struct PrefabOverrides {
    Opt<Transform> transform;
    Opt<Name> name;
    ankerl::unordered_dense::map<StrID, std::vector<byte>> dynamic_components;
};

class PrefabRegistry {
public:
    PrefabRegistry() = default;

    void RegisterPrefab(PrefabBlueprint blueprint);
    [[nodiscard]] bool HasPrefab(StrID id) const noexcept;
    [[nodiscard]] Opt<PrefabBlueprint> Resolve(StrID id) const;

    [[nodiscard]] Entity Instantiate(EntityStore& registry, StrID prefab_id,
                                     DynamicPodStorage* dynamic_storage = nullptr,
                                     const PrefabOverrides& overrides = {}) const;

    void clear();

private:
    ankerl::unordered_dense::map<StrID, PrefabBlueprint> m_prefabs;
};

} // namespace sim
