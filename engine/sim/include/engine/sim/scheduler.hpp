#pragma once

#include <engine/core/jobs.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/event_queue.hpp>

#include <array>
#include <entt/entity/organizer.hpp>
#include <entt/entity/registry.hpp>
#include <functional>
#include <utility>
#include <vector>

namespace engine::sim {

using namespace engine::types;
using engine::core::StrId;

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

    void register_system(SimPhase phase, StrId id, SystemFn fn, i32 priority = 0);
    [[nodiscard]] bool has_system(StrId id) const noexcept;
    // Registers a new system and fails if the id already exists in any phase.
    bool try_register_system(SimPhase phase, StrId id, SystemFn fn, i32 priority = 0);
    // Detaches the active system; its override layers stay dormant keyed by id and
    // reattach when a system with that id is registered again.
    bool unregister_system(StrId id);
    bool disable_system(StrId id);
    bool enable_system(StrId id);
    bool replace_system(StrId id, SystemFn replacement);
    bool wrap_system(StrId id, WrapSystemFn wrapper);
    // Updates the priority of an active system and marks its phase for re-sorting.
    bool set_priority(StrId id, i32 priority);

    // Function and enabled state inherit independently. Highest (order, owner) wins.
    bool set_override(StrId id, StrId owner, u64 order, SystemFn replacement, Opt<bool> enabled);
    // Rollback can restore an override before the owner of the base system is reloaded.
    bool restore_override(StrId id, StrId owner, u64 order, SystemFn replacement, Opt<bool> enabled);
    bool remove_override(StrId id, StrId owner);

    // Teardown during a callback disables the target now and destroys its callable after the tick.
    void retire_system(StrId id) noexcept;
    void retire_override(StrId id, StrId owner) noexcept;
    [[nodiscard]] bool dispatching() const noexcept { return ticking_; }

    void tick(entt::registry& registry, f64 dt, EventQueue* events = nullptr);

    // Partitions an entt::organizer dependency graph into topological waves and executes each wave
    // in parallel on JobSystem (preparing all storages on the calling thread first).
    // Returns the number of parallel waves executed.
    static u32 execute_organizer_waves(entt::organizer& organizer, entt::registry& registry, core::JobSystem& jobs);

    void clear();

private:
    struct OverrideLayer {
        StrId owner;
        u64 order;
        SystemFn replacement;
        Opt<bool> enabled;
    };

    struct SystemEntry {
        StrId id;
        i32 priority;
        SystemFn fn;
        const SystemFn* replacement{};
        bool base_enabled{true};
        bool enabled{true};
    };

    struct OverrideSet {
        StrId id;
        std::vector<OverrideLayer> layers;
    };
    [[nodiscard]] SystemEntry* find_system(StrId id) noexcept;
    bool install(SimPhase phase, StrId id, SystemFn fn, i32 priority, bool update);
    bool set_enabled(StrId id, bool enabled);
    bool apply_override(StrId id, OverrideLayer layer, bool restore);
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

} // namespace engine::sim
