#include "luau_reload.hpp"

#include "luau_internal.hpp"

#include <algorithm>

namespace sim {

void LuauReload::Commit() {
    for (const auto& event : events) m_runtime.EventsBus().Emit<LuauNamedEvent>(event);
    for (const auto& event : structured_events) {
        m_runtime.EventsBus().Emit<LuauStructuredEvent>(
            LuauStructuredEvent{event.name, event.fields, event.from_script});
    }
    for (const auto& event : hook_events) {
        m_runtime.EventsBus().Emit<ScriptHookEvent>(ScriptHookEvent{event.name, event.fields});
    }
}

void LuauReload::ExcludeSystem(StrID id) {
    m_removed.push_back(id);
}

bool LuauReload::HasSystem(StrID id) const {
    return std::ranges::contains(m_added, id) ||
           (!std::ranges::contains(m_removed, id) && m_runtime.Scheduler().HasSystem(id));
}

bool LuauReload::RegisterSystem(StrID id) {
    if (id.empty() || HasSystem(id)) return false;
    m_added.push_back(id);
    return true;
}

} // namespace sim
