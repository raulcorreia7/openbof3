#include <engine/core/raii/scope_exit.hpp>
#include <engine/sim/event_queue.hpp>
#include <engine/sim/scheduler.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sim {

void PhaseScheduler::Resolve(SystemEntry& entry) noexcept {
    entry.replacement = nullptr;
    entry.enabled = entry.base_enabled;
    const auto it = std::ranges::find(m_overrides, entry.id, &OverrideSet::id);
    if (it == m_overrides.end()) return;

    const auto higher = [](const OverrideLayer& layer, const OverrideLayer* best) {
        return !best || layer.order > best->order || (layer.order == best->order && layer.owner > best->owner);
    };
    const OverrideLayer* function = nullptr;
    const OverrideLayer* enabled = nullptr;
    for (const auto& layer : it->layers) {
        if (layer.owner.empty()) continue;
        if (layer.replacement && higher(layer, function)) function = &layer;
        if (layer.enabled && higher(layer, enabled)) enabled = &layer;
    }
    if (function) entry.replacement = &function->replacement;
    if (enabled) entry.enabled = *enabled->enabled;
}

bool PhaseScheduler::HasSystem(StrID id) const noexcept {
    return std::ranges::any_of(
        m_phases, [id](const auto& list) { return std::ranges::find(list, id, &SystemEntry::id) != list.end(); });
}

PhaseScheduler::SystemEntry* PhaseScheduler::FindSystem(StrID id) noexcept {
    if (id.empty()) return nullptr;
    for (auto& list : m_phases) {
        const auto it = std::ranges::find(list, id, &SystemEntry::id);
        if (it != list.end()) return &*it;
    }
    return nullptr;
}

void PhaseScheduler::RegisterSystem(SimPhase phase, StrID id, SystemFn fn, i32 priority) {
    (void)Install(phase, id, std::move(fn), priority, true);
}

bool PhaseScheduler::TryRegisterSystem(SimPhase phase, StrID id, SystemFn fn, i32 priority) {
    return Install(phase, id, std::move(fn), priority, false);
}

bool PhaseScheduler::Install(SimPhase phase, StrID id, SystemFn fn, i32 priority, bool update) {
    const auto index = static_cast<usize>(phase);
    if (m_ticking || index >= kPhaseCount || id.empty() || !fn) return false;
    auto& list = m_phases[index];
    auto* entry = FindSystem(id);
    if (entry) {
        if (!update || std::ranges::find(list, id, &SystemEntry::id) == list.end()) return false;
        entry->fn = std::move(fn);
        entry->priority = priority;
        entry->base_enabled = true;
    } else {
        entry = &list.emplace_back(id, priority, std::move(fn));
    }
    Resolve(*entry);
    m_dirty[index] = true;
    return true;
}

bool PhaseScheduler::UnregisterSystem(StrID id) {
    if (m_ticking || id.empty()) return false;
    for (auto& list : m_phases) {
        const auto it = std::ranges::find(list, id, &SystemEntry::id);
        if (it == list.end()) continue;
        list.erase(it);
        return true;
    }
    return false;
}

bool PhaseScheduler::SetEnabled(StrID id, bool enabled) {
    auto* entry = FindSystem(id);
    if (m_ticking || !entry) return false;
    entry->base_enabled = enabled;
    Resolve(*entry);
    return true;
}

bool PhaseScheduler::DisableSystem(StrID id) {
    return SetEnabled(id, false);
}
bool PhaseScheduler::EnableSystem(StrID id) {
    return SetEnabled(id, true);
}

bool PhaseScheduler::ReplaceSystem(StrID id, SystemFn replacement) {
    auto* entry = FindSystem(id);
    if (m_ticking || !entry || !replacement) return false;
    entry->fn = std::move(replacement);
    return true;
}

bool PhaseScheduler::SetPriority(StrID id, i32 priority) {
    if (m_ticking || id.empty()) return false;
    for (usize p = 0; p < kPhaseCount; ++p) {
        auto& list = m_phases[p];
        const auto it = std::ranges::find(list, id, &SystemEntry::id);
        if (it == list.end()) continue;
        if (it->priority != priority) {
            it->priority = priority;
            m_dirty[p] = true;
        }
        return true;
    }
    return false;
}

Opt<i32> PhaseScheduler::Priority(StrID id) const noexcept {
    if (id.empty()) return std::nullopt;
    for (const auto& list : m_phases) {
        const auto it = std::ranges::find(list, id, &SystemEntry::id);
        if (it != list.end()) return it->priority;
    }
    return std::nullopt;
}

bool PhaseScheduler::WrapSystem(StrID id, WrapSystemFn wrapper) {
    auto* entry = FindSystem(id);
    if (m_ticking || !entry || !wrapper) return false;
    entry->fn = [w = std::move(wrapper), next = std::move(entry->fn)](f64 dt) { w(dt, next); };
    return true;
}

bool PhaseScheduler::SetOverride(StrID id, StrID owner, u64 order, SystemFn replacement, Opt<bool> enabled) {
    return ApplyOverride(id, {owner, order, std::move(replacement), enabled}, false);
}

bool PhaseScheduler::RestoreOverride(StrID id, StrID owner, u64 order, SystemFn replacement, Opt<bool> enabled) {
    return ApplyOverride(id, {owner, order, std::move(replacement), enabled}, true);
}

bool PhaseScheduler::ApplyOverride(StrID id, OverrideLayer layer, bool restore) {
    if (m_ticking || id.empty() || layer.owner.empty()) return false;
    auto* entry = FindSystem(id);
    if (!entry && !restore) return false;
    const auto group = std::ranges::find(m_overrides, id, &OverrideSet::id);
    auto& layers = group == m_overrides.end() ? m_overrides.emplace_back(OverrideSet{id, {}}).layers : group->layers;
    const auto it = std::ranges::find(layers, layer.owner, &OverrideLayer::owner);
    if (it == layers.end())
        layers.push_back(std::move(layer));
    else
        *it = std::move(layer);
    if (entry) Resolve(*entry);
    return true;
}

bool PhaseScheduler::RemoveOverride(StrID id, StrID owner) {
    if (m_ticking || owner.empty()) return false;
    const auto it = std::ranges::find(m_overrides, id, &OverrideSet::id);
    if (it == m_overrides.end()) return false;
    if (!std::erase_if(it->layers, [owner](const auto& layer) { return layer.owner == owner; })) return false;
    if (it->layers.empty()) m_overrides.erase(it);
    if (auto* entry = FindSystem(id)) Resolve(*entry);
    return true;
}

void PhaseScheduler::RetireSystem(StrID id) noexcept {
    if (!m_ticking) {
        (void)UnregisterSystem(id);
    } else if (auto* entry = FindSystem(id)) {
        entry->enabled = false;
        entry->id = {};
        m_retired = true;
    }
}

void PhaseScheduler::RetireOverride(StrID id, StrID owner) noexcept {
    if (!m_ticking) {
        (void)RemoveOverride(id, owner);
        return;
    }
    const auto it = std::ranges::find(m_overrides, id, &OverrideSet::id);
    if (it == m_overrides.end() || owner.empty()) return;
    const auto layer = std::ranges::find(it->layers, owner, &OverrideLayer::owner);
    if (layer == it->layers.end()) return;
    layer->owner = {};
    m_retired = true;
    if (auto* entry = FindSystem(id)) Resolve(*entry);
}

void PhaseScheduler::FinishTick() noexcept {
    if (m_retired) {
        for (auto& group : m_overrides) {
            if (std::erase_if(group.layers, [](const auto& layer) { return layer.owner.empty(); })) {
                if (auto* entry = FindSystem(group.id)) Resolve(*entry);
            }
        }
        std::erase_if(m_overrides, [](const auto& group) { return group.layers.empty(); });
        for (auto& list : m_phases) std::erase_if(list, [](const auto& entry) { return entry.id.empty(); });
        m_retired = false;
    }
    m_ticking = false;
}

void PhaseScheduler::Tick(f64 dt, EventQueue* events) {
    if (m_ticking) throw std::logic_error("Cannot run a nested simulation tick");
    auto guard = core::raii::MakeScopeExit([this] { FinishTick(); });
    m_ticking = true;
    bool may_have_events = (events != nullptr);
    for (usize p = 0; p < kPhaseCount; ++p) {
        auto& list = m_phases[p];
        if (list.empty()) {
            if (may_have_events) {
                events->Flush();
                may_have_events = false;
            }
            continue;
        }
        if (m_dirty[p]) {
            std::ranges::sort(list, [](const SystemEntry& a, const SystemEntry& b) {
                return a.priority != b.priority ? a.priority < b.priority : a.id < b.id;
            });
            m_dirty[p] = false;
        }
        bool ran_any = false;
        for (const auto& entry : list) {
            if (!entry.enabled) continue;
            const auto& fn = entry.replacement ? *entry.replacement : entry.fn;
            fn(dt);
            ran_any = true;
        }
        if (events && (may_have_events || ran_any)) {
            events->Flush();
            may_have_events = false;
        }
    }
}

void PhaseScheduler::clear() {
    if (m_ticking) return;
    for (auto& list : m_phases) list.clear();
    m_overrides.clear();
    m_dirty.fill(false);
}

} // namespace sim
