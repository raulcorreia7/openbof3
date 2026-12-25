#include <openbof/modding/trigger_registry.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <utility>

namespace openbof::modding {

struct TriggerRegistry::TriggerIndex {
    using TriggerKey = std::pair<Str, Str>;
    ankerl::unordered_dense::map<TriggerKey, Str> trigger_to_event;
};

TriggerRegistry::TriggerRegistry() : m_index(core::MakeHeapBox<TriggerIndex>()) {}
TriggerRegistry::~TriggerRegistry() = default;
TriggerRegistry::TriggerRegistry(TriggerRegistry&&) noexcept = default;
TriggerRegistry& TriggerRegistry::operator=(TriggerRegistry&&) noexcept = default;

TriggerRegistry::Entry* TriggerRegistry::FindLiveEntry(StrView mod_id, StrView trigger_id) {
    const TriggerIndex::TriggerKey key{Str(mod_id), Str(trigger_id)};
    const auto indexed = m_index->trigger_to_event.find(key);
    if (indexed == m_index->trigger_to_event.end()) return nullptr;

    for (Entry& entry : m_pending_entries) {
        if (entry.alive && entry.spec.mod_id == mod_id && entry.spec.id == trigger_id) {
            return &entry;
        }
    }

    const auto bucket = m_buckets.find(indexed->second);
    if (bucket == m_buckets.end()) return nullptr;
    for (Entry& entry : bucket->second.entries) {
        if (entry.alive && entry.spec.mod_id == mod_id && entry.spec.id == trigger_id) {
            return &entry;
        }
    }
    return nullptr;
}

TriggerRegistry::Entry* TriggerRegistry::FindAliveById(StrView trigger_id) {
    for (Entry& entry : m_pending_entries) {
        if (entry.alive && entry.spec.id == trigger_id) return &entry;
    }
    for (auto& [_, bucket] : m_buckets) {
        for (Entry& entry : bucket.entries) {
            if (entry.alive && entry.spec.id == trigger_id) return &entry;
        }
    }
    return nullptr;
}

void TriggerRegistry::IndexEntry(const TriggerSpec& spec) {
    m_index->trigger_to_event.insert_or_assign(TriggerIndex::TriggerKey{spec.mod_id, spec.id}, spec.event_name);
    IdLookup& lookup = m_id_lookup[spec.id];
    if (lookup.count == 0) lookup.mod_id = spec.mod_id;
    ++lookup.count;
}

void TriggerRegistry::UnindexEntry(const TriggerSpec& spec) {
    m_index->trigger_to_event.erase(TriggerIndex::TriggerKey{spec.mod_id, spec.id});
    const auto lookup = m_id_lookup.find(spec.id);
    if (lookup == m_id_lookup.end()) return;

    if (lookup->second.count <= 1) {
        m_id_lookup.erase(lookup);
        return;
    }
    --lookup->second.count;
    if (lookup->second.count != 1) return;

    const Entry* remaining = FindAliveById(spec.id);
    if (remaining == nullptr) {
        m_id_lookup.erase(lookup);
        return;
    }
    lookup->second.mod_id = remaining->spec.mod_id;
}

Expected<void, Str> TriggerRegistry::RegisterTrigger(TriggerSpec spec, TriggerCondition condition, ActionFn action) {
    if (spec.id.empty()) return std::unexpected(Str{"trigger id must not be empty"});
    if (spec.event_name.empty()) return std::unexpected(Str{"trigger event_name must not be empty"});
    if (!action) return std::unexpected(Str{"trigger action must not be empty"});

    (void)UnregisterScoped(spec.mod_id, spec.id);
    Entry entry{std::move(spec), std::move(condition), std::move(action), ++m_next_seq, false, {}, true};

    if (m_dispatch_depth > 0) {
        m_pending_entries.push_back(std::move(entry));
        IndexEntry(m_pending_entries.back().spec);
        return {};
    }

    EventBucket& bucket = m_buckets[entry.spec.event_name];
    bucket.entries.push_back(std::move(entry));
    bucket.dirty = true;
    IndexEntry(bucket.entries.back().spec);
    return {};
}

bool TriggerRegistry::UnregisterScoped(StrView mod_id, StrView trigger_id) {
    const TriggerIndex::TriggerKey key{Str(mod_id), Str(trigger_id)};
    const auto indexed = m_index->trigger_to_event.find(key);
    if (indexed == m_index->trigger_to_event.end()) return false;
    const Str event_name = indexed->second;

    bool found_pending = false;
    for (Entry& entry : m_pending_entries) {
        if (!entry.alive || entry.spec.mod_id != mod_id || entry.spec.id != trigger_id) continue;
        entry.alive = false;
        UnindexEntry(entry.spec);
        found_pending = true;
        break;
    }
    if (found_pending) {
        if (m_dispatch_depth == 0) {
            std::erase_if(m_pending_entries, [](const Entry& entry) { return !entry.alive; });
        } else {
            m_deferred_cleanup = true;
        }
        return true;
    }

    const auto bucket = m_buckets.find(event_name);
    if (bucket == m_buckets.end()) {
        m_index->trigger_to_event.erase(key);
        return false;
    }

    auto& entries = bucket->second.entries;
    for (usize i = 0; i < entries.size(); ++i) {
        Entry& entry = entries[i];
        if (!entry.alive || entry.spec.mod_id != mod_id || entry.spec.id != trigger_id) continue;
        entry.alive = false;
        UnindexEntry(entry.spec);
        if (m_dispatch_depth == 0) {
            entries.erase(entries.begin() + static_cast<isize>(i));
            if (entries.empty()) m_buckets.erase(bucket);
        } else {
            m_deferred_cleanup = true;
        }
        return true;
    }

    m_index->trigger_to_event.erase(key);
    return false;
}

bool TriggerRegistry::Unregister(StrView mod_id, StrView trigger_id) {
    return UnregisterScoped(mod_id, trigger_id);
}

bool TriggerRegistry::Unregister(StrView trigger_id) {
    const auto lookup = m_id_lookup.find(trigger_id);
    if (lookup == m_id_lookup.end() || lookup->second.count != 1) return false;
    const Str mod_id = lookup->second.mod_id;
    return UnregisterScoped(mod_id, trigger_id);
}

usize TriggerRegistry::UnregisterMod(StrView mod_id) {
    return UnregisterModBefore(mod_id, m_next_seq);
}

usize TriggerRegistry::UnregisterModBefore(StrView mod_id, u64 max_seq) {
    usize removed = 0;
    for (auto it = m_buckets.begin(); it != m_buckets.end();) {
        auto& entries = it->second.entries;
        for (Entry& entry : entries) {
            if (!entry.alive || entry.spec.mod_id != mod_id || entry.seq > max_seq) continue;
            entry.alive = false;
            UnindexEntry(entry.spec);
            ++removed;
        }
        if (m_dispatch_depth == 0) {
            std::erase_if(entries, [](const Entry& entry) { return !entry.alive; });
            if (entries.empty()) {
                it = m_buckets.erase(it);
                continue;
            }
        }
        ++it;
    }

    for (Entry& entry : m_pending_entries) {
        if (!entry.alive || entry.spec.mod_id != mod_id || entry.seq > max_seq) continue;
        entry.alive = false;
        UnindexEntry(entry.spec);
        ++removed;
    }
    if (m_dispatch_depth == 0) {
        std::erase_if(m_pending_entries, [](const Entry& entry) { return !entry.alive; });
    } else if (removed > 0) {
        m_deferred_cleanup = true;
    }
    return removed;
}

usize TriggerRegistry::UnregisterModAfter(StrView mod_id, u64 min_seq) {
    usize removed = 0;
    for (auto it = m_buckets.begin(); it != m_buckets.end();) {
        auto& entries = it->second.entries;
        for (Entry& entry : entries) {
            if (!entry.alive || entry.spec.mod_id != mod_id || entry.seq <= min_seq) continue;
            entry.alive = false;
            UnindexEntry(entry.spec);
            ++removed;
        }
        if (m_dispatch_depth == 0) {
            std::erase_if(entries, [](const Entry& entry) { return !entry.alive; });
            if (entries.empty()) {
                it = m_buckets.erase(it);
                continue;
            }
        }
        ++it;
    }

    for (Entry& entry : m_pending_entries) {
        if (!entry.alive || entry.spec.mod_id != mod_id || entry.seq <= min_seq) continue;
        entry.alive = false;
        UnindexEntry(entry.spec);
        ++removed;
    }
    if (m_dispatch_depth == 0) {
        std::erase_if(m_pending_entries, [](const Entry& entry) { return !entry.alive; });
    } else if (removed > 0) {
        m_deferred_cleanup = true;
    }
    return removed;
}

bool TriggerRegistry::SetEnabledScoped(StrView mod_id, StrView trigger_id, bool enabled) {
    Entry* entry = FindLiveEntry(mod_id, trigger_id);
    if (entry == nullptr) return false;
    entry->spec.enabled = enabled;
    return true;
}

bool TriggerRegistry::SetEnabled(StrView mod_id, StrView trigger_id, bool enabled) {
    return SetEnabledScoped(mod_id, trigger_id, enabled);
}

bool TriggerRegistry::SetEnabled(StrView trigger_id, bool enabled) {
    const auto lookup = m_id_lookup.find(trigger_id);
    if (lookup == m_id_lookup.end() || lookup->second.count != 1) return false;
    const Str mod_id = lookup->second.mod_id;
    return SetEnabledScoped(mod_id, trigger_id, enabled);
}

bool TriggerRegistry::ResetScoped(StrView mod_id, StrView trigger_id) {
    Entry* entry = FindLiveEntry(mod_id, trigger_id);
    if (entry == nullptr) return false;
    entry->fired_once = false;
    entry->last_fired_tick.reset();
    return true;
}

bool TriggerRegistry::Reset(StrView mod_id, StrView trigger_id) {
    return ResetScoped(mod_id, trigger_id);
}

bool TriggerRegistry::Reset(StrView trigger_id) {
    const auto lookup = m_id_lookup.find(trigger_id);
    if (lookup == m_id_lookup.end() || lookup->second.count != 1) return false;
    const Str mod_id = lookup->second.mod_id;
    return ResetScoped(mod_id, trigger_id);
}

usize TriggerRegistry::Count() const noexcept {
    return m_index ? m_index->trigger_to_event.size() : 0u;
}

usize TriggerRegistry::CountForEvent(StrView event_name) const noexcept {
    usize count = 0;
    const auto it = m_buckets.find(event_name);
    if (it != m_buckets.end()) {
        for (const Entry& entry : it->second.entries) {
            if (entry.alive) ++count;
        }
    }
    for (const Entry& entry : m_pending_entries) {
        if (entry.alive && entry.spec.event_name == event_name) ++count;
    }
    return count;
}

void TriggerRegistry::clear() {
    if (m_dispatch_depth > 0) {
        for (auto& [_, bucket] : m_buckets) {
            for (Entry& entry : bucket.entries) entry.alive = false;
        }
        for (Entry& entry : m_pending_entries) entry.alive = false;
        m_index->trigger_to_event.clear();
        m_id_lookup.clear();
        m_deferred_cleanup = true;
        return;
    }

    m_buckets.clear();
    m_pending_entries.clear();
    m_index->trigger_to_event.clear();
    m_id_lookup.clear();
    m_deferred_cleanup = false;
}

} // namespace openbof::modding
