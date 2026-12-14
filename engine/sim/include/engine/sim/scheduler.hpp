#pragma once

// Ordered PhaseScheduler with Replaceable System Registry (disable/replace/wrap by StrId)
// and entt::organizer parallel dependency-graph wave execution on engine::core::JobSystem.

#include <engine/core/jobs.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/events.hpp>

#include <entt/entity/organizer.hpp>
#include <entt/entity/registry.hpp>

#include <array>
#include <functional>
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

    void register_system(SimPhase phase, StrId id, SystemFn fn, i32 priority = 0);
    bool unregister_system(StrId id);
    bool disable_system(StrId id);
    bool enable_system(StrId id);
    bool replace_system(StrId id, SystemFn replacement);
    bool wrap_system(StrId id, WrapSystemFn wrapper);

    // Executes all enabled systems in strict SimPhase order, flushing `events` at each phase barrier.
    void tick(entt::registry& registry, f64 dt, EventQueue* events = nullptr);

    // Partitions an entt::organizer dependency graph into topological waves and executes each wave
    // in parallel on JobSystem (preparing all storages on the calling thread first).
    // Returns the number of parallel waves executed.
    static u32 execute_organizer_waves(entt::organizer& organizer, entt::registry& registry, core::JobSystem& jobs);

    void clear();

private:
    struct SystemEntry {
        StrId id{};
        i32 priority = 0;
        bool enabled = true;
        SystemFn fn;
    };

    SystemEntry* find_system(StrId id) noexcept;

    static constexpr usize kPhaseCount = static_cast<usize>(SimPhase::Count);
    std::array<std::vector<SystemEntry>, kPhaseCount> phases_{};
    std::array<bool, kPhaseCount> dirty_{};
};

} // namespace engine::sim
