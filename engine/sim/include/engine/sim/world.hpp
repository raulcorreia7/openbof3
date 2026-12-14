#pragma once

// SimWorld: single owner of the EnTT registry, meta context, dispatcher, relations,
// reflection catalog, dynamic POD storage, prefabs, events, rules, scheduler, and mod saves.

#include <engine/sim/components.hpp>
#include <engine/sim/events.hpp>
#include <engine/sim/hierarchy.hpp>
#include <engine/sim/prefab.hpp>
#include <engine/sim/reflection.hpp>
#include <engine/sim/relations.hpp>
#include <engine/sim/scheduler.hpp>
#include <engine/sim/snapshot.hpp>

#include <entt/entity/registry.hpp>
#include <entt/meta/context.hpp>
#include <entt/signal/dispatcher.hpp>

namespace engine::sim {

class SimWorld {
public:
    SimWorld();
    ~SimWorld();

    SimWorld(const SimWorld&) = delete;
    SimWorld& operator=(const SimWorld&) = delete;

    [[nodiscard]] entt::registry& registry() noexcept { return registry_; }
    [[nodiscard]] const entt::registry& registry() const noexcept { return registry_; }

    [[nodiscard]] entt::meta_ctx& meta_ctx() noexcept { return meta_ctx_; }
    [[nodiscard]] const entt::meta_ctx& meta_ctx() const noexcept { return meta_ctx_; }

    [[nodiscard]] entt::dispatcher& dispatcher() noexcept { return events_.dispatcher(); }
    [[nodiscard]] const entt::dispatcher& dispatcher() const noexcept { return events_.dispatcher(); }

    [[nodiscard]] RelationStore& relations() noexcept { return relations_; }
    [[nodiscard]] const RelationStore& relations() const noexcept { return relations_; }

    [[nodiscard]] ReflectionCatalog& reflection() noexcept { return reflection_; }
    [[nodiscard]] const ReflectionCatalog& reflection() const noexcept { return reflection_; }

    [[nodiscard]] DynamicPodStorage& dynamic_storage() noexcept { return dynamic_storage_; }
    [[nodiscard]] const DynamicPodStorage& dynamic_storage() const noexcept { return dynamic_storage_; }

    [[nodiscard]] PrefabRegistry& prefabs() noexcept { return prefabs_; }
    [[nodiscard]] const PrefabRegistry& prefabs() const noexcept { return prefabs_; }

    [[nodiscard]] EventQueue& events() noexcept { return events_; }
    [[nodiscard]] const EventQueue& events() const noexcept { return events_; }

    [[nodiscard]] RulePipelineRegistry& rules() noexcept { return rules_; }
    [[nodiscard]] const RulePipelineRegistry& rules() const noexcept { return rules_; }

    [[nodiscard]] PhaseScheduler& scheduler() noexcept { return scheduler_; }
    [[nodiscard]] const PhaseScheduler& scheduler() const noexcept { return scheduler_; }

    [[nodiscard]] ModSaveStore& mod_saves() noexcept { return mod_saves_; }
    [[nodiscard]] const ModSaveStore& mod_saves() const noexcept { return mod_saves_; }

    void tick(f64 dt);

private:
    void on_entity_destroyed(entt::registry&, entt::entity entity);

    entt::registry registry_{};
    entt::meta_ctx meta_ctx_{};
    RelationStore relations_{};
    ReflectionCatalog reflection_;
    DynamicPodStorage dynamic_storage_{};
    PrefabRegistry prefabs_{};
    EventQueue events_{};
    RulePipelineRegistry rules_{};
    PhaseScheduler scheduler_{};
    ModSaveStore mod_saves_{};
    ConnectionGroup internal_connections_{};
};

} // namespace engine::sim
