#pragma once

#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_profile.hpp>

namespace sim {

// Control scripts stage events and system edits transactionally; only a successful load commits.
class LuauReload {
public:
    explicit LuauReload(SimRuntime& runtime) : m_runtime(runtime) {}

    void Commit();
    void ExcludeSystem(StrID id);
    [[nodiscard]] bool HasSystem(StrID id) const;
    [[nodiscard]] bool RegisterSystem(StrID id);
    const ModSaveStore* restored{};
    ModSaveStore staged_saves{};

    std::vector<LuauNamedEvent> events;
    struct PendingStructuredEvent {
        StrID name{};
        std::vector<std::pair<Str, LuauScalar>> fields;
        bool from_script = false;
    };
    std::vector<PendingStructuredEvent> structured_events;
    std::vector<PendingStructuredEvent> hook_events;

private:
    SimRuntime& m_runtime;
    std::vector<StrID> m_removed;
    std::vector<StrID> m_added;
};

} // namespace sim
