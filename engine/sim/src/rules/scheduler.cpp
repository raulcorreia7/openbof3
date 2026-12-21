#include <engine/sim/scheduler.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace engine::sim {

void PhaseScheduler::resolve(SystemEntry& entry) noexcept {
    entry.replacement = nullptr;
    entry.enabled = entry.base_enabled;
    const auto it = std::ranges::find(overrides_, entry.id, &OverrideSet::id);
    if (it == overrides_.end()) return;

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

bool PhaseScheduler::has_system(StrId id) const noexcept {
    return std::ranges::any_of(
        phases_, [id](const auto& list) { return std::ranges::find(list, id, &SystemEntry::id) != list.end(); });
}

PhaseScheduler::SystemEntry* PhaseScheduler::find_system(StrId id) noexcept {
    if (id.empty()) return nullptr;
    for (auto& list : phases_) {
        const auto it = std::ranges::find(list, id, &SystemEntry::id);
        if (it != list.end()) return &*it;
    }
    return nullptr;
}

void PhaseScheduler::register_system(SimPhase phase, StrId id, SystemFn fn, i32 priority) {
    (void)install(phase, id, std::move(fn), priority, true);
}

bool PhaseScheduler::try_register_system(SimPhase phase, StrId id, SystemFn fn, i32 priority) {
    return install(phase, id, std::move(fn), priority, false);
}

bool PhaseScheduler::install(SimPhase phase, StrId id, SystemFn fn, i32 priority, bool update) {
    const auto index = static_cast<usize>(phase);
    if (ticking_ || index >= kPhaseCount || id.empty() || !fn) return false;
    auto& list = phases_[index];
    auto* entry = find_system(id);
    if (entry) {
        if (!update || std::ranges::find(list, id, &SystemEntry::id) == list.end()) return false;
        entry->fn = std::move(fn);
        entry->priority = priority;
        entry->base_enabled = true;
    } else {
        entry = &list.emplace_back(id, priority, std::move(fn));
    }
    resolve(*entry);
    dirty_[index] = true;
    return true;
}

bool PhaseScheduler::unregister_system(StrId id) {
    if (ticking_ || id.empty()) return false;
    for (auto& list : phases_) {
        const auto it = std::ranges::find(list, id, &SystemEntry::id);
        if (it == list.end()) continue;
        list.erase(it);
        return true;
    }
    return false;
}

bool PhaseScheduler::set_enabled(StrId id, bool enabled) {
    auto* entry = find_system(id);
    if (ticking_ || !entry) return false;
    entry->base_enabled = enabled;
    resolve(*entry);
    return true;
}

bool PhaseScheduler::disable_system(StrId id) {
    return set_enabled(id, false);
}
bool PhaseScheduler::enable_system(StrId id) {
    return set_enabled(id, true);
}

bool PhaseScheduler::replace_system(StrId id, SystemFn replacement) {
    auto* entry = find_system(id);
    if (ticking_ || !entry || !replacement) return false;
    entry->fn = std::move(replacement);
    return true;
}

bool PhaseScheduler::set_priority(StrId id, i32 priority) {
    if (ticking_ || id.empty()) return false;
    for (usize p = 0; p < kPhaseCount; ++p) {
        auto& list = phases_[p];
        const auto it = std::ranges::find(list, id, &SystemEntry::id);
        if (it == list.end()) continue;
        if (it->priority != priority) {
            it->priority = priority;
            dirty_[p] = true;
        }
        return true;
    }
    return false;
}

bool PhaseScheduler::wrap_system(StrId id, WrapSystemFn wrapper) {
    auto* entry = find_system(id);
    if (ticking_ || !entry || !wrapper) return false;
    entry->fn = [w = std::move(wrapper), next = std::move(entry->fn)](entt::registry& reg, f64 dt) {
        w(reg, dt, next);
    };
    return true;
}

bool PhaseScheduler::set_override(StrId id, StrId owner, u64 order, SystemFn replacement, Opt<bool> enabled) {
    return apply_override(id, {owner, order, std::move(replacement), enabled}, false);
}

bool PhaseScheduler::restore_override(StrId id, StrId owner, u64 order, SystemFn replacement, Opt<bool> enabled) {
    return apply_override(id, {owner, order, std::move(replacement), enabled}, true);
}

bool PhaseScheduler::apply_override(StrId id, OverrideLayer layer, bool restore) {
    if (ticking_ || id.empty() || layer.owner.empty()) return false;
    auto* entry = find_system(id);
    if (!entry && !restore) return false;
    const auto group = std::ranges::find(overrides_, id, &OverrideSet::id);
    auto& layers = group == overrides_.end() ? overrides_.emplace_back(OverrideSet{id, {}}).layers : group->layers;
    const auto it = std::ranges::find(layers, layer.owner, &OverrideLayer::owner);
    if (it == layers.end())
        layers.push_back(std::move(layer));
    else
        *it = std::move(layer);
    if (entry) resolve(*entry);
    return true;
}

bool PhaseScheduler::remove_override(StrId id, StrId owner) {
    if (ticking_ || owner.empty()) return false;
    const auto it = std::ranges::find(overrides_, id, &OverrideSet::id);
    if (it == overrides_.end()) return false;
    if (!std::erase_if(it->layers, [owner](const auto& layer) { return layer.owner == owner; })) return false;
    if (it->layers.empty()) overrides_.erase(it);
    if (auto* entry = find_system(id)) resolve(*entry);
    return true;
}

void PhaseScheduler::retire_system(StrId id) noexcept {
    if (!ticking_) {
        (void)unregister_system(id);
    } else if (auto* entry = find_system(id)) {
        entry->enabled = false;
        entry->id = {};
        retired_ = true;
    }
}

void PhaseScheduler::retire_override(StrId id, StrId owner) noexcept {
    if (!ticking_) {
        (void)remove_override(id, owner);
        return;
    }
    const auto it = std::ranges::find(overrides_, id, &OverrideSet::id);
    if (it == overrides_.end() || owner.empty()) return;
    const auto layer = std::ranges::find(it->layers, owner, &OverrideLayer::owner);
    if (layer == it->layers.end()) return;
    layer->owner = {};
    retired_ = true;
    if (auto* entry = find_system(id)) resolve(*entry);
}

void PhaseScheduler::finish_tick() noexcept {
    if (retired_) {
        for (auto& group : overrides_) {
            if (std::erase_if(group.layers, [](const auto& layer) { return layer.owner.empty(); })) {
                if (auto* entry = find_system(group.id)) resolve(*entry);
            }
        }
        std::erase_if(overrides_, [](const auto& group) { return group.layers.empty(); });
        for (auto& list : phases_) std::erase_if(list, [](const auto& entry) { return entry.id.empty(); });
        retired_ = false;
    }
    ticking_ = false;
}

void PhaseScheduler::tick(entt::registry& registry, f64 dt, EventQueue* events) {
    if (ticking_) throw std::logic_error("Cannot run a nested simulation tick");
    struct Guard {
        PhaseScheduler& scheduler;
        ~Guard() { scheduler.finish_tick(); }
    } guard{*this};
    ticking_ = true;
    for (usize p = 0; p < kPhaseCount; ++p) {
        auto& list = phases_[p];
        if (dirty_[p]) {
            std::ranges::sort(list, [](const SystemEntry& a, const SystemEntry& b) {
                return a.priority != b.priority ? a.priority < b.priority : a.id < b.id;
            });
            dirty_[p] = false;
        }
        for (const auto& entry : list) {
            if (!entry.enabled) continue;
            const auto& fn = entry.replacement ? *entry.replacement : entry.fn;
            fn(registry, dt);
        }
        if (events) events->flush();
    }
}

u32 PhaseScheduler::execute_organizer_waves(entt::organizer& organizer, entt::registry& registry,
                                            core::JobSystem& jobs) {
    const auto graph = organizer.graph();
    const usize n = graph.size();
    if (n == 0) return 0;

    // Prepare all storages on the calling thread before parallel execution.
    for (const auto& vertex : graph) {
        vertex.prepare(registry);
    }

    std::vector<usize> in_degree(n, 0);
    std::vector<usize> current_wave;
    current_wave.reserve(n);

    for (usize i = 0; i < n; ++i) {
        in_degree[i] = graph[i].in_edges().size();
        if (in_degree[i] == 0) {
            current_wave.push_back(i);
        }
    }

    u32 wave_count = 0;
    std::vector<usize> next_wave;
    next_wave.reserve(n);

    while (!current_wave.empty()) {
        ++wave_count;
        if (current_wave.size() == 1) {
            const auto& v = graph[current_wave[0]];
            if (v.callback() != nullptr) {
                v.callback()(v.data(), registry);
            }
        } else {
            jobs.parallel_for(static_cast<u32>(current_wave.size()), 1u, [&](u32 start, u32 end, u32) {
                for (u32 idx = start; idx < end; ++idx) {
                    const auto& v = graph[current_wave[idx]];
                    if (v.callback() != nullptr) {
                        v.callback()(v.data(), registry);
                    }
                }
            });
        }

        next_wave.clear();
        for (const usize completed : current_wave) {
            for (const usize dep : graph[completed].out_edges()) {
                if (in_degree[dep] > 0) {
                    --in_degree[dep];
                    if (in_degree[dep] == 0) {
                        next_wave.push_back(dep);
                    }
                }
            }
        }
        current_wave.swap(next_wave);
    }

    return wave_count;
}

void PhaseScheduler::clear() {
    if (ticking_) return;
    for (auto& list : phases_) list.clear();
    overrides_.clear();
    dirty_.fill(false);
}

} // namespace engine::sim
