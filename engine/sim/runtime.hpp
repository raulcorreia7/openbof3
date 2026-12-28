#pragma once

// SimRuntime: non-ECS simulation runtime owning memory arenas, event bus,
// rule pipelines, phase scheduler, mod save store, host bridge, and optional physics.

#include <engine/core/memory/context.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/events.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/rule_pipeline.hpp>
#include <engine/sim/scheduler.hpp>

namespace sim {

class SimRuntime {
public:
    SimRuntime() = default;
    ~SimRuntime() = default;

    SimRuntime(const SimRuntime&) = delete;
    SimRuntime& operator=(const SimRuntime&) = delete;

    [[nodiscard]] EventBus& EventsBus() noexcept { return m_event_bus; }
    [[nodiscard]] const EventBus& EventsBus() const noexcept { return m_event_bus; }

    [[nodiscard]] core::MemoryContext& Memory() noexcept { return m_memory; }
    [[nodiscard]] const core::MemoryContext& Memory() const noexcept { return m_memory; }

    [[nodiscard]] core::FrameArena& FrameArena() noexcept { return m_memory.FrameBuffers(); }
    [[nodiscard]] core::AreaArena& SceneArena() noexcept { return m_memory.SceneArena(); }

    void BeginFrame(f64 dt = 0.0, bool decommit_excess = false);
    void EndFrame();
    void ResetScene(StrView scene_name = {}, bool decommit_excess = true);

    [[nodiscard]] EventQueue& Events() noexcept { return m_event_bus.Queue(); }
    [[nodiscard]] const EventQueue& Events() const noexcept { return m_event_bus.Queue(); }

    [[nodiscard]] RulePipelineRegistry& Rules() noexcept { return m_rules; }
    [[nodiscard]] const RulePipelineRegistry& Rules() const noexcept { return m_rules; }

    [[nodiscard]] PhaseScheduler& Scheduler() noexcept { return m_scheduler; }
    [[nodiscard]] const PhaseScheduler& Scheduler() const noexcept { return m_scheduler; }

    [[nodiscard]] ModSaveStore& ModSaves() noexcept { return m_mod_saves; }
    [[nodiscard]] const ModSaveStore& ModSaves() const noexcept { return m_mod_saves; }

    [[nodiscard]] HostBridge& Bridge() noexcept { return m_bridge; }
    [[nodiscard]] const HostBridge& Bridge() const noexcept { return m_bridge; }

    [[nodiscard]] PhysicsWorld& EnablePhysics();
    [[nodiscard]] PhysicsWorld* Physics() noexcept { return m_physics ? &*m_physics : nullptr; }
    [[nodiscard]] const PhysicsWorld* Physics() const noexcept { return m_physics ? &*m_physics : nullptr; }

    [[nodiscard]] core::memory::ModBag& HostData() noexcept { return m_host_data; }
    [[nodiscard]] const core::memory::ModBag& HostData() const noexcept { return m_host_data; }

    [[nodiscard]] bool Dispatching() const noexcept {
        return m_scheduler.Dispatching() || Events().Dispatching() || m_rules.Dispatching();
    }

    void Tick(f64 dt);

private:
    core::MemoryContext m_memory{};
    EventBus m_event_bus{};
    RulePipelineRegistry m_rules{};
    PhaseScheduler m_scheduler{};
    ModSaveStore m_mod_saves{};
    HostBridge m_bridge{};
    Opt<PhysicsWorld> m_physics{};
    core::memory::ModBag m_host_data{};
};

} // namespace sim
