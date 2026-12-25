#pragma once

// SimWorld: single owner of the EnTT registry, meta context, relations,
// reflection catalog, dynamic POD storage, prefabs, events, rules, scheduler, and mod saves.

#include <engine/core/memory/memory_context.hpp>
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

    [[nodiscard]] entt::registry& Registry() noexcept { return m_ecs.registry; }
    [[nodiscard]] const entt::registry& Registry() const noexcept { return m_ecs.registry; }

    [[nodiscard]] entt::meta_ctx& MetaCtx() noexcept { return m_ecs.meta_ctx; }
    [[nodiscard]] const entt::meta_ctx& MetaCtx() const noexcept { return m_ecs.meta_ctx; }

    [[nodiscard]] sim::EventBus& EventsBus() noexcept { return m_services.event_bus; }
    [[nodiscard]] const sim::EventBus& EventsBus() const noexcept { return m_services.event_bus; }

    [[nodiscard]] core::MemoryContext& Memory() noexcept { return m_services.memory; }
    [[nodiscard]] const core::MemoryContext& Memory() const noexcept { return m_services.memory; }

    [[nodiscard]] core::FrameArena& FrameArena() noexcept { return m_services.memory.FrameBuffers(); }
    [[nodiscard]] core::AreaArena& SceneArena() noexcept { return m_services.memory.SceneArena(); }
    [[nodiscard]] core::TLSFPool& TlsfPool() noexcept { return m_services.memory.TlsfPool(); }

    void BeginFrame(f64 dt = 0.0, bool decommit_excess = false);
    void EndFrame();
    void ResetScene(StrView scene_name = {}, bool decommit_excess = true);

    [[nodiscard]] RelationStore& Relations() noexcept { return m_ecs.relations; }
    [[nodiscard]] const RelationStore& Relations() const noexcept { return m_ecs.relations; }

    [[nodiscard]] ReflectionCatalog& Reflection() noexcept { return m_ecs.reflection; }
    [[nodiscard]] const ReflectionCatalog& Reflection() const noexcept { return m_ecs.reflection; }

    [[nodiscard]] DynamicPodStorage& DynamicStorage() noexcept { return m_ecs.dynamic_storage; }
    [[nodiscard]] const DynamicPodStorage& DynamicStorage() const noexcept { return m_ecs.dynamic_storage; }

    [[nodiscard]] PrefabRegistry& Prefabs() noexcept { return m_ecs.prefabs; }
    [[nodiscard]] const PrefabRegistry& Prefabs() const noexcept { return m_ecs.prefabs; }

    [[nodiscard]] EventQueue& Events() noexcept { return m_services.event_bus.Queue(); }
    [[nodiscard]] const EventQueue& Events() const noexcept { return m_services.event_bus.Queue(); }

    [[nodiscard]] RulePipelineRegistry& Rules() noexcept { return m_execution.rules; }
    [[nodiscard]] const RulePipelineRegistry& Rules() const noexcept { return m_execution.rules; }

    [[nodiscard]] PhaseScheduler& Scheduler() noexcept { return m_execution.scheduler; }
    [[nodiscard]] const PhaseScheduler& Scheduler() const noexcept { return m_execution.scheduler; }

    [[nodiscard]] ModSaveStore& ModSaves() noexcept { return m_services.mod_saves; }
    [[nodiscard]] const ModSaveStore& ModSaves() const noexcept { return m_services.mod_saves; }

    [[nodiscard]] bool Dispatching() const noexcept {
        return m_execution.scheduler.Dispatching() || Events().Dispatching() || m_execution.rules.Dispatching();
    }
    void Tick(f64 dt);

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

    void OnEntityDestroyed(entt::registry&, entt::entity entity);

    ECSState m_ecs{};
    RuntimeServices m_services{};
    ExecutionState m_execution{};
    // Kept last so internal signal connections disconnect before owned ECS stores unwind.
    ConnectionGroup m_internal_connections{};
};

} // namespace sim
