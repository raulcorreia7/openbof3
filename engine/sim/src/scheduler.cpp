#include <engine/sim/scheduler.hpp>

#include <algorithm>
#include <utility>

namespace engine::sim {

void PhaseScheduler::register_system(SimPhase phase, StrId id, SystemFn fn, i32 priority) {
    const usize idx = static_cast<usize>(phase);
    if (idx >= kPhaseCount || id.empty() || !fn) return;

    auto& list = phases_[idx];
    for (SystemEntry& entry : list) {
        if (entry.id == id) {
            entry.fn = std::move(fn);
            entry.priority = priority;
            entry.enabled = true;
            dirty_[idx] = true;
            return;
        }
    }

    list.push_back(SystemEntry{id, priority, true, std::move(fn)});
    dirty_[idx] = true;
}

PhaseScheduler::SystemEntry* PhaseScheduler::find_system(StrId id) noexcept {
    for (auto& list : phases_) {
        for (SystemEntry& entry : list) {
            if (entry.id == id) return &entry;
        }
    }
    return nullptr;
}

bool PhaseScheduler::unregister_system(StrId id) {
    for (auto& list : phases_) {
        const auto it = std::find_if(list.begin(), list.end(), [id](const SystemEntry& e) { return e.id == id; });
        if (it != list.end()) {
            list.erase(it);
            return true;
        }
    }
    return false;
}

bool PhaseScheduler::disable_system(StrId id) {
    if (SystemEntry* entry = find_system(id)) {
        entry->enabled = false;
        return true;
    }
    return false;
}

bool PhaseScheduler::enable_system(StrId id) {
    if (SystemEntry* entry = find_system(id)) {
        entry->enabled = true;
        return true;
    }
    return false;
}

bool PhaseScheduler::replace_system(StrId id, SystemFn replacement) {
    if (!replacement) return false;
    if (SystemEntry* entry = find_system(id)) {
        entry->fn = std::move(replacement);
        return true;
    }
    return false;
}

bool PhaseScheduler::wrap_system(StrId id, WrapSystemFn wrapper) {
    if (!wrapper) return false;
    if (SystemEntry* entry = find_system(id)) {
        SystemFn prev = std::move(entry->fn);
        entry->fn = [w = std::move(wrapper), next = std::move(prev)](entt::registry& reg, f64 dt) {
            w(reg, dt, next);
        };
        return true;
    }
    return false;
}

void PhaseScheduler::tick(entt::registry& registry, f64 dt, EventQueue* events) {
    for (usize p = 0; p < kPhaseCount; ++p) {
        auto& list = phases_[p];
        if (dirty_[p]) {
            std::stable_sort(list.begin(), list.end(), [](const SystemEntry& a, const SystemEntry& b) {
                if (a.priority != b.priority) return a.priority < b.priority;
                return a.id < b.id;
            });
            dirty_[p] = false;
        }

        for (const SystemEntry& entry : list) {
            if (entry.enabled && entry.fn) {
                entry.fn(registry, dt);
            }
        }

        if (events != nullptr) {
            events->flush();
        }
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
    for (auto& list : phases_) list.clear();
    dirty_.fill(false);
}

} // namespace engine::sim
