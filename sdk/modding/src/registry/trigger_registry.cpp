#include <openbof/modding/trigger_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {

TriggerRegistry::Entry* TriggerRegistry::find_live_entry(StrView mod_id, StrView trigger_id) {
    const TriggerKey key{Str(mod_id), Str(trigger_id)};
    const auto indexed = trigger_to_event_.find(key);
    if (indexed == trigger_to_event_.end()) return nullptr;

    for (Entry& entry : pending_entries_) {
        if (entry.alive && entry.spec.mod_id == mod_id && entry.spec.id == trigger_id) {
            return &entry;
        }
    }

    const auto bucket = buckets_.find(indexed->second);
    if (bucket == buckets_.end()) return nullptr;
    for (Entry& entry : bucket->second.entries) {
        if (entry.alive && entry.spec.mod_id == mod_id && entry.spec.id == trigger_id) {
            return &entry;
        }
    }
    return nullptr;
}

TriggerRegistry::Entry* TriggerRegistry::find_alive_by_id(StrView trigger_id) {
    for (Entry& entry : pending_entries_) {
        if (entry.alive && entry.spec.id == trigger_id) return &entry;
    }
    for (auto& [_, bucket] : buckets_) {
        for (Entry& entry : bucket.entries) {
            if (entry.alive && entry.spec.id == trigger_id) return &entry;
        }
    }
    return nullptr;
}

void TriggerRegistry::index_entry(const TriggerSpec& spec) {
    trigger_to_event_.insert_or_assign(TriggerKey{spec.mod_id, spec.id}, spec.event_name);
    IdLookup& lookup = id_lookup_[spec.id];
    if (lookup.count == 0) lookup.mod_id = spec.mod_id;
    ++lookup.count;
}

void TriggerRegistry::unindex_entry(const TriggerSpec& spec) {
    trigger_to_event_.erase(TriggerKey{spec.mod_id, spec.id});
    const auto lookup = id_lookup_.find(spec.id);
    if (lookup == id_lookup_.end()) return;

    if (lookup->second.count <= 1) {
        id_lookup_.erase(lookup);
        return;
    }
    --lookup->second.count;
    if (lookup->second.count != 1) return;

    const Entry* remaining = find_alive_by_id(spec.id);
    if (remaining == nullptr) {
        id_lookup_.erase(lookup);
        return;
    }
    lookup->second.mod_id = remaining->spec.mod_id;
}

Expected<void, Str> TriggerRegistry::register_trigger(TriggerSpec spec, TriggerCondition condition, ActionFn action) {
    if (spec.id.empty()) return std::unexpected(Str{"trigger id must not be empty"});
    if (spec.event_name.empty()) return std::unexpected(Str{"trigger event_name must not be empty"});
    if (!action) return std::unexpected(Str{"trigger action must not be empty"});

    (void)unregister_scoped(spec.mod_id, spec.id);
    Entry entry{std::move(spec), std::move(condition), std::move(action), ++next_seq_, false, {}, true};

    if (dispatch_depth_ > 0) {
        pending_entries_.push_back(std::move(entry));
        index_entry(pending_entries_.back().spec);
        return {};
    }

    EventBucket& bucket = buckets_[entry.spec.event_name];
    bucket.entries.push_back(std::move(entry));
    bucket.dirty = true;
    index_entry(bucket.entries.back().spec);
    return {};
}

bool TriggerRegistry::unregister_scoped(StrView mod_id, StrView trigger_id) {
    const TriggerKey key{Str(mod_id), Str(trigger_id)};
    const auto indexed = trigger_to_event_.find(key);
    if (indexed == trigger_to_event_.end()) return false;
    const Str event_name = indexed->second;

    bool found_pending = false;
    for (Entry& entry : pending_entries_) {
        if (!entry.alive || entry.spec.mod_id != mod_id || entry.spec.id != trigger_id) continue;
        entry.alive = false;
        unindex_entry(entry.spec);
        found_pending = true;
        break;
    }
    if (found_pending) {
        if (dispatch_depth_ == 0) {
            std::erase_if(pending_entries_, [](const Entry& entry) { return !entry.alive; });
        } else {
            deferred_cleanup_ = true;
        }
        return true;
    }

    const auto bucket = buckets_.find(event_name);
    if (bucket == buckets_.end()) {
        trigger_to_event_.erase(key);
        return false;
    }

    auto& entries = bucket->second.entries;
    for (usize i = 0; i < entries.size(); ++i) {
        Entry& entry = entries[i];
        if (!entry.alive || entry.spec.mod_id != mod_id || entry.spec.id != trigger_id) continue;
        entry.alive = false;
        unindex_entry(entry.spec);
        if (dispatch_depth_ == 0) {
            entries.erase(entries.begin() + static_cast<isize>(i));
            if (entries.empty()) buckets_.erase(bucket);
        } else {
            deferred_cleanup_ = true;
        }
        return true;
    }

    trigger_to_event_.erase(key);
    return false;
}

bool TriggerRegistry::unregister(StrView mod_id, StrView trigger_id) {
    return unregister_scoped(mod_id, trigger_id);
}

bool TriggerRegistry::unregister(StrView trigger_id) {
    const auto lookup = id_lookup_.find(trigger_id);
    if (lookup == id_lookup_.end() || lookup->second.count != 1) return false;
    const Str mod_id = lookup->second.mod_id;
    return unregister_scoped(mod_id, trigger_id);
}

usize TriggerRegistry::unregister_mod(StrView mod_id) {
    usize removed = 0;
    for (auto it = buckets_.begin(); it != buckets_.end();) {
        auto& entries = it->second.entries;
        for (Entry& entry : entries) {
            if (!entry.alive || entry.spec.mod_id != mod_id) continue;
            entry.alive = false;
            unindex_entry(entry.spec);
            ++removed;
        }
        if (dispatch_depth_ == 0) {
            std::erase_if(entries, [](const Entry& entry) { return !entry.alive; });
            if (entries.empty()) {
                it = buckets_.erase(it);
                continue;
            }
        }
        ++it;
    }

    for (Entry& entry : pending_entries_) {
        if (!entry.alive || entry.spec.mod_id != mod_id) continue;
        entry.alive = false;
        unindex_entry(entry.spec);
        ++removed;
    }
    if (dispatch_depth_ == 0) {
        std::erase_if(pending_entries_, [](const Entry& entry) { return !entry.alive; });
    } else if (removed > 0) {
        deferred_cleanup_ = true;
    }
    return removed;
}

bool TriggerRegistry::set_enabled_scoped(StrView mod_id, StrView trigger_id, bool enabled) {
    Entry* entry = find_live_entry(mod_id, trigger_id);
    if (entry == nullptr) return false;
    entry->spec.enabled = enabled;
    return true;
}

bool TriggerRegistry::set_enabled(StrView mod_id, StrView trigger_id, bool enabled) {
    return set_enabled_scoped(mod_id, trigger_id, enabled);
}

bool TriggerRegistry::set_enabled(StrView trigger_id, bool enabled) {
    const auto lookup = id_lookup_.find(trigger_id);
    if (lookup == id_lookup_.end() || lookup->second.count != 1) return false;
    const Str mod_id = lookup->second.mod_id;
    return set_enabled_scoped(mod_id, trigger_id, enabled);
}

bool TriggerRegistry::reset_scoped(StrView mod_id, StrView trigger_id) {
    Entry* entry = find_live_entry(mod_id, trigger_id);
    if (entry == nullptr) return false;
    entry->fired_once = false;
    entry->last_fired_tick.reset();
    return true;
}

bool TriggerRegistry::reset(StrView mod_id, StrView trigger_id) {
    return reset_scoped(mod_id, trigger_id);
}

bool TriggerRegistry::reset(StrView trigger_id) {
    const auto lookup = id_lookup_.find(trigger_id);
    if (lookup == id_lookup_.end() || lookup->second.count != 1) return false;
    const Str mod_id = lookup->second.mod_id;
    return reset_scoped(mod_id, trigger_id);
}

usize TriggerRegistry::count() const noexcept {
    return trigger_to_event_.size();
}

usize TriggerRegistry::count_for_event(StrView event_name) const noexcept {
    usize count = 0;
    const auto it = buckets_.find(event_name);
    if (it != buckets_.end()) {
        for (const Entry& entry : it->second.entries) {
            if (entry.alive) ++count;
        }
    }
    for (const Entry& entry : pending_entries_) {
        if (entry.alive && entry.spec.event_name == event_name) ++count;
    }
    return count;
}

void TriggerRegistry::clear() {
    if (dispatch_depth_ > 0) {
        for (auto& [_, bucket] : buckets_) {
            for (Entry& entry : bucket.entries) entry.alive = false;
        }
        for (Entry& entry : pending_entries_) entry.alive = false;
        trigger_to_event_.clear();
        id_lookup_.clear();
        deferred_cleanup_ = true;
        return;
    }

    buckets_.clear();
    pending_entries_.clear();
    trigger_to_event_.clear();
    id_lookup_.clear();
    deferred_cleanup_ = false;
}

} // namespace openbof::modding
