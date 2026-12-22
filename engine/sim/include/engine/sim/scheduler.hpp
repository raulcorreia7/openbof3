#pragma once

#include <engine/base/jobs.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_queue.hpp>

#include <array>
#include <entt/entity/organizer.hpp>
#include <entt/entity/registry.hpp>
#include <functional>
#include <utility>
#include <vector>

namespace sim {

using namespace core;
using core::StrID;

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

    void register_system(SimPhase phase, StrID id, SystemFn fn, i32 priority = 0);
    [[nodiscard]] bool has_system(StrID id) const noexcept;
    // Registers a new system and fails if the id already exists in any phase.
    bool try_register_system(SimPhase phase, StrID id, SystemFn fn, i32 priority = 0);
    // Detaches the active system; its override layers stay dormant keyed by id and
    // reattach when a system with that id is registered again.
    bool unregister_system(StrID id);
    bool disable_system(StrID id);
    bool enable_system(StrID id);
    bool replace_system(StrID id, SystemFn replacement);
    bool wrap_system(StrID id, WrapSystemFn wrapper);
    // Updates the priority of an active system and marks its phase for re-sorting.
    bool set_priority(StrID id, i32 priority);

    // Function and enabled state inherit independently. Highest (order, owner) wins.
    bool set_override(StrID id, StrID owner, u64 order, SystemFn replacement, Opt<bool> enabled);
    // Rollback can restore an override before the owner of the base system is reloaded.
    bool restore_override(StrID id, StrID owner, u64 order, SystemFn replacement, Opt<bool> enabled);
    bool remove_override(StrID id, StrID owner);

    // Teardown during a callback disables the target now and destroys its callable after the tick.
    void retire_system(StrID id) noexcept;
    void retire_override(StrID id, StrID owner) noexcept;
    [[nodiscard]] bool dispatching() const noexcept { return ticking_; }

    void tick(entt::registry& registry, f64 dt, EventQueue* events = nullptr);

    // Partitions an entt::organizer dependency graph into topological waves and executes each wave
    // in parallel on JobSystem (preparing all storages on the calling thread first).
    // Returns the number of parallel waves executed.
    static u32 execute_organizer_waves(entt::organizer& organizer, entt::registry& registry, core::JobSystem& jobs);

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
    [[nodiscard]] SystemEntry* find_system(StrID id) noexcept;
    bool install(SimPhase phase, StrID id, SystemFn fn, i32 priority, bool update);
    bool set_enabled(StrID id, bool enabled);
    bool apply_override(StrID id, OverrideLayer layer, bool restore);
    void resolve(SystemEntry& entry) noexcept;
    void finish_tick() noexcept;

    static constexpr usize kPhaseCount = static_cast<usize>(SimPhase::Count);
    std::array<std::vector<SystemEntry>, kPhaseCount> phases_{};
    std::array<bool, kPhaseCount> dirty_{};
    // Override storage outlives a detached base. Recompute the cached pointer on every layer edit.
    std::vector<OverrideSet> overrides_;
    bool ticking_{};
    bool retired_{};
};

} // namespace sim
