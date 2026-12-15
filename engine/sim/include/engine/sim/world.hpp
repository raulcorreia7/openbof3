#pragma once

// SimWorld: single owner of the EnTT registry, meta context, dispatcher, relations,
// reflection catalog, dynamic POD storage, prefabs, events, rules, scheduler, and mod saves.

#include <engine/core/memory_context.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/event_bus.hpp>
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

    [[nodiscard]] EventBus& event_bus() noexcept { return event_bus_; }
    [[nodiscard]] const EventBus& event_bus() const noexcept { return event_bus_; }

    [[nodiscard]] core::MemoryContext& memory() noexcept { return memory_; }
    [[nodiscard]] const core::MemoryContext& memory() const noexcept { return memory_; }

    [[nodiscard]] core::FrameArena& frame_arena() noexcept { return memory_.frame_arena(); }
    [[nodiscard]] core::AreaArena& scene_arena() noexcept { return memory_.scene_arena(); }
    [[nodiscard]] core::TlsfPool& tlsf_pool() noexcept { return memory_.tlsf_pool(); }

    void begin_frame(f64 dt = 0.0, bool decommit_excess = false);
    void end_frame();
    void reset_scene(StrView scene_name = {}, bool decommit_excess = true);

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
    EventBus event_bus_{events_.dispatcher()};
    core::MemoryContext memory_{};
    RulePipelineRegistry rules_{};
    PhaseScheduler scheduler_{};
    ModSaveStore mod_saves_{};
    ConnectionGroup internal_connections_{};
};

} // namespace engine::sim
