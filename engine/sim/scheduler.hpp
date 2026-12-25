#pragma once

#include <engine/core/jobs/jobs.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/event_queue.hpp>

#include <array>
#include <entt/entity/organizer.hpp>
#include <entt/entity/registry.hpp>
#include <functional>
#include <utility>
#include <vector>

namespace sim {

using core::f64;
using core::i32;
using core::JobSystem;
using core::Opt;
using core::StrID;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

enum class SimPhase : u8 {
    PreSim = 0,
    Input,
    Sim,
    Rules,
    Physics,
    PostSim,
    RenderPrep,
    Count,
};

using SystemFn = std::function<void(entt::registry&, f64 dt)>;
using WrapSystemFn = std::function<void(entt::registry&, f64 dt, const SystemFn& next)>;

class PhaseScheduler {
public:
    PhaseScheduler() = default;
    PhaseScheduler(const PhaseScheduler&) = delete;
    PhaseScheduler& operator=(const PhaseScheduler&) = delete;

    void RegisterSystem(SimPhase phase, StrID id, SystemFn fn, i32 priority = 0);
    [[nodiscard]] bool HasSystem(StrID id) const noexcept;
    // Registers a new system and fails if the id already exists in any phase.
    bool TryRegisterSystem(SimPhase phase, StrID id, SystemFn fn, i32 priority = 0);
    // Detaches the active system; its override layers stay dormant keyed by id and
    // reattach when a system with that id is registered again.
    bool UnregisterSystem(StrID id);
    bool DisableSystem(StrID id);
    bool EnableSystem(StrID id);
    bool ReplaceSystem(StrID id, SystemFn replacement);
    bool WrapSystem(StrID id, WrapSystemFn wrapper);
    // Updates the priority of an active system and marks its phase for re-sorting.
    bool SetPriority(StrID id, i32 priority);

    // Function and enabled state inherit independently. Highest (order, owner) wins.
    bool SetOverride(StrID id, StrID owner, u64 order, SystemFn replacement, Opt<bool> enabled);
    // Rollback can restore an override before the owner of the base system is reloaded.
    bool RestoreOverride(StrID id, StrID owner, u64 order, SystemFn replacement, Opt<bool> enabled);
    bool RemoveOverride(StrID id, StrID owner);

    // Teardown during a callback disables the target now and destroys its callable after the tick.
    void RetireSystem(StrID id) noexcept;
    void RetireOverride(StrID id, StrID owner) noexcept;
    [[nodiscard]] bool Dispatching() const noexcept { return m_ticking; }

    void Tick(entt::registry& registry, f64 dt, EventQueue* events = nullptr);

    // Partitions an entt::organizer dependency graph into topological waves and executes each wave
    // in parallel on JobSystem (preparing all storages on the calling thread first).
    // Returns the number of parallel waves executed.
    static u32 ExecuteOrganizerWaves(entt::organizer& organizer, entt::registry& registry, core::JobSystem& jobs);

    void clear();

private:
    struct OverrideLayer {
        StrID owner;
        u64 order;
        SystemFn replacement;
        Opt<bool> enabled;
    };

    struct SystemEntry {
        StrID id;
        i32 priority;
        SystemFn fn;
        const SystemFn* replacement{};
        bool base_enabled{true};
        bool enabled{true};
    };

    struct OverrideSet {
        StrID id;
        std::vector<OverrideLayer> layers;
    };
    [[nodiscard]] SystemEntry* FindSystem(StrID id) noexcept;
    bool Install(SimPhase phase, StrID id, SystemFn fn, i32 priority, bool update);
    bool SetEnabled(StrID id, bool enabled);
    bool ApplyOverride(StrID id, OverrideLayer layer, bool restore);
    void Resolve(SystemEntry& entry) noexcept;
    void FinishTick() noexcept;

    static constexpr usize kPhaseCount = static_cast<usize>(SimPhase::Count);
    std::array<std::vector<SystemEntry>, kPhaseCount> m_phases{};
    std::array<bool, kPhaseCount> m_dirty{};
    // Override storage outlives a detached base. Recompute the cached pointer on every layer edit.
    std::vector<OverrideSet> m_overrides;
    bool m_ticking{};
    bool m_retired{};
};

} // namespace sim
