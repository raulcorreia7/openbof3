#pragma once

// SimWorld: single owner of the EnTT registry, meta context, relations,
// reflection catalog, dynamic POD storage, prefabs, events, rules, scheduler, and mod saves.

#include <engine/base/memory_context.hpp>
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

namespace sim {

class SimWorld {
public:
    SimWorld();
    ~SimWorld();

    SimWorld(const SimWorld&) = delete;
    SimWorld& operator=(const SimWorld&) = delete;

    [[nodiscard]] entt::registry& registry() noexcept { return ecs_.registry; }
    [[nodiscard]] const entt::registry& registry() const noexcept { return ecs_.registry; }

    [[nodiscard]] entt::meta_ctx& meta_ctx() noexcept { return ecs_.meta_ctx; }
    [[nodiscard]] const entt::meta_ctx& meta_ctx() const noexcept { return ecs_.meta_ctx; }

    [[nodiscard]] EventBus& event_bus() noexcept { return services_.event_bus; }
    [[nodiscard]] const EventBus& event_bus() const noexcept { return services_.event_bus; }

    [[nodiscard]] core::MemoryContext& memory() noexcept { return services_.memory; }
    [[nodiscard]] const core::MemoryContext& memory() const noexcept { return services_.memory; }

    [[nodiscard]] core::FrameArena& frame_arena() noexcept { return services_.memory.frame_arena(); }
    [[nodiscard]] core::AreaArena& scene_arena() noexcept { return services_.memory.scene_arena(); }
    [[nodiscard]] core::TLSFPool& tlsf_pool() noexcept { return services_.memory.tlsf_pool(); }

    void begin_frame(f64 dt = 0.0, bool decommit_excess = false);
    void end_frame();
    void reset_scene(StrView scene_name = {}, bool decommit_excess = true);

    [[nodiscard]] RelationStore& relations() noexcept { return ecs_.relations; }
    [[nodiscard]] const RelationStore& relations() const noexcept { return ecs_.relations; }

    [[nodiscard]] ReflectionCatalog& reflection() noexcept { return ecs_.reflection; }
    [[nodiscard]] const ReflectionCatalog& reflection() const noexcept { return ecs_.reflection; }

    [[nodiscard]] DynamicPodStorage& dynamic_storage() noexcept { return ecs_.dynamic_storage; }
    [[nodiscard]] const DynamicPodStorage& dynamic_storage() const noexcept { return ecs_.dynamic_storage; }

    [[nodiscard]] PrefabRegistry& prefabs() noexcept { return ecs_.prefabs; }
    [[nodiscard]] const PrefabRegistry& prefabs() const noexcept { return ecs_.prefabs; }

    [[nodiscard]] EventQueue& events() noexcept { return services_.event_bus.queue(); }
    [[nodiscard]] const EventQueue& events() const noexcept { return services_.event_bus.queue(); }

    [[nodiscard]] RulePipelineRegistry& rules() noexcept { return execution_.rules; }
    [[nodiscard]] const RulePipelineRegistry& rules() const noexcept { return execution_.rules; }

    [[nodiscard]] PhaseScheduler& scheduler() noexcept { return execution_.scheduler; }
    [[nodiscard]] const PhaseScheduler& scheduler() const noexcept { return execution_.scheduler; }

    [[nodiscard]] ModSaveStore& mod_saves() noexcept { return services_.mod_saves; }
    [[nodiscard]] const ModSaveStore& mod_saves() const noexcept { return services_.mod_saves; }

    [[nodiscard]] bool dispatching() const noexcept {
        return execution_.scheduler.dispatching() || events().dispatching() || execution_.rules.dispatching();
    }
    void tick(f64 dt);

private:
    struct ECSState {
        entt::registry registry{};
        entt::meta_ctx meta_ctx{};
        RelationStore relations{};
        ReflectionCatalog reflection;
        DynamicPodStorage dynamic_storage{};
        PrefabRegistry prefabs{};

        ECSState() : reflection(meta_ctx) {}
    };

    struct RuntimeServices {
        EventBus event_bus{};
        core::MemoryContext memory{};
        ModSaveStore mod_saves{};
    };

    struct ExecutionState {
        RulePipelineRegistry rules{};
        PhaseScheduler scheduler{};
    };

    void on_entity_destroyed(entt::registry&, entt::entity entity);

    ECSState ecs_{};
    RuntimeServices services_{};
    ExecutionState execution_{};
    // Kept last so internal signal connections disconnect before owned ECS stores unwind.
    ConnectionGroup internal_connections_{};
};

} // namespace sim
