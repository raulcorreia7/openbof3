#include <openbof3/modding/trigger_registry.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace openbof3::sdk::modding {

namespace {

[[nodiscard]] Opt<f64> extract_numeric(const PrototypeValue& v) noexcept {
    if (const auto* fv = std::get_if<f64>(&v)) return *fv;
    if (const auto* iv = std::get_if<i64>(&v)) return static_cast<f64>(*iv);
    return std::nullopt;
}

[[nodiscard]] bool values_equal(const PrototypeValue& a, const PrototypeValue& b) {
    if (a.index() == b.index()) {
        return a == b;
    }
    const auto na = extract_numeric(a);
    const auto nb = extract_numeric(b);
    if (na && nb) {
        return std::abs(*na - *nb) <= 1e-9;
    }
    return false;
}

} // namespace

TriggerCondition TriggerCondition::always() {
    return TriggerCondition{Kind::Always, {}, {}, 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_exists(Str field_name) {
    return TriggerCondition{Kind::FieldExists, std::move(field_name), {}, 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_equals(Str field_name, PrototypeValue value) {
    return TriggerCondition{Kind::FieldEquals, std::move(field_name), std::move(value), 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_not_equals(Str field_name, PrototypeValue value) {
    return TriggerCondition{Kind::FieldNotEquals, std::move(field_name), std::move(value), 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_gte(Str field_name, f64 min_val) {
    return TriggerCondition{Kind::FieldGte, std::move(field_name), {}, min_val, {}, {}};
}

TriggerCondition TriggerCondition::field_lte(Str field_name, f64 max_val) {
    return TriggerCondition{Kind::FieldLte, std::move(field_name), {}, max_val, {}, {}};
}

TriggerCondition TriggerCondition::all_of(std::vector<TriggerCondition> conditions) {
    return TriggerCondition{Kind::AllOf, {}, {}, 0.0, std::move(conditions), {}};
}

TriggerCondition TriggerCondition::any_of(std::vector<TriggerCondition> conditions) {
    return TriggerCondition{Kind::AnyOf, {}, {}, 0.0, std::move(conditions), {}};
}

TriggerCondition TriggerCondition::negate(TriggerCondition child) {
    std::vector<TriggerCondition> list;
    list.push_back(std::move(child));
    return TriggerCondition{Kind::Not, {}, {}, 0.0, std::move(list), {}};
}

TriggerCondition TriggerCondition::custom(PredicateFn fn) {
    return TriggerCondition{Kind::Custom, {}, {}, 0.0, {}, std::move(fn)};
}

bool TriggerCondition::evaluate(const TriggerContext& ctx) const {
    switch (kind) {
    case Kind::Always:
        return true;
    case Kind::FieldExists:
        return ctx.data.contains(field);
    case Kind::FieldEquals: {
        const auto it = ctx.data.find(field);
        return it != ctx.data.end() && values_equal(it->second, expected);
    }
    case Kind::FieldNotEquals: {
        const auto it = ctx.data.find(field);
        return it == ctx.data.end() || !values_equal(it->second, expected);
    }
    case Kind::FieldGte: {
        const auto it = ctx.data.find(field);
        if (it == ctx.data.end()) return false;
        const auto num = extract_numeric(it->second);
        return num.has_value() && *num >= threshold;
    }
    case Kind::FieldLte: {
        const auto it = ctx.data.find(field);
        if (it == ctx.data.end()) return false;
        const auto num = extract_numeric(it->second);
        return num.has_value() && *num <= threshold;
    }
    case Kind::AllOf:
        for (const TriggerCondition& child : children) {
            if (!child.evaluate(ctx)) return false;
        }
        return true;
    case Kind::AnyOf:
        for (const TriggerCondition& child : children) {
            if (child.evaluate(ctx)) return true;
        }
        return false;
    case Kind::Not:
        return !children.empty() && !children.front().evaluate(ctx);
    case Kind::Custom:
        return custom_fn && custom_fn(ctx);
    }
    return false;
}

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

void TriggerRegistry::ensure_sorted(EventBucket& bucket) {
    if (!bucket.dirty) return;
    std::ranges::sort(bucket.entries, [](const Entry& a, const Entry& b) {
        if (a.spec.priority != b.spec.priority) return a.spec.priority < b.spec.priority;
        if (a.spec.mod_id != b.spec.mod_id) return a.spec.mod_id < b.spec.mod_id;
        if (a.spec.id != b.spec.id) return a.spec.id < b.spec.id;
        return a.seq < b.seq;
    });
    bucket.dirty = false;
}

void TriggerRegistry::finish_dispatch() {
    if (dispatch_depth_ == 0) return;
    --dispatch_depth_;
    if (dispatch_depth_ != 0) return;

    if (deferred_cleanup_) {
        for (auto it = buckets_.begin(); it != buckets_.end();) {
            auto& entries = it->second.entries;
            std::erase_if(entries, [](const Entry& entry) { return !entry.alive; });
            if (entries.empty()) {
                it = buckets_.erase(it);
            } else {
                ++it;
            }
        }
        deferred_cleanup_ = false;
    }

    for (Entry& entry : pending_entries_) {
        if (!entry.alive) continue;
        EventBucket& bucket = buckets_[entry.spec.event_name];
        bucket.entries.push_back(std::move(entry));
        bucket.dirty = true;
    }
    pending_entries_.clear();
}

TriggerReport TriggerRegistry::fire(TriggerContext& ctx) {
    TriggerReport report{};
    const auto it = buckets_.find(ctx.event_name);
    if (it == buckets_.end()) return report;

    ++dispatch_depth_;
    try {
        EventBucket& bucket = it->second;
        ensure_sorted(bucket);

        auto record_failure = [&](const Entry& entry, StrView message) {
            TriggerFailure fail{entry.spec.id, entry.spec.mod_id, ctx.event_name, Str(message)};
            if (error_sink_) error_sink_(fail);
            report.failures.push_back(std::move(fail));
        };

        for (Entry& entry : bucket.entries) {
            if (!entry.alive || !entry.spec.enabled) continue;
            if (entry.spec.once && entry.fired_once) continue;
            if (entry.spec.cooldown_ticks > 0 && entry.last_fired_tick.has_value() &&
                ctx.tick >= *entry.last_fired_tick &&
                (ctx.tick - *entry.last_fired_tick) < static_cast<u64>(entry.spec.cooldown_ticks)) {
                continue;
            }

            ++report.evaluated_count;
            bool matched = false;
            bool condition_ok = false;
            Str condition_error;
            try {
                matched = entry.condition.evaluate(ctx);
                condition_ok = true;
            } catch (const std::exception& ex) {
                condition_error = Str{"condition threw: "} + ex.what();
            } catch (...) {
                condition_error = "condition threw unknown exception";
            }
            if (!condition_ok) {
                record_failure(entry, condition_error);
                continue;
            }

            if (!matched || !entry.alive) continue;

            bool acted = false;
            Str action_error;
            try {
                auto res = entry.action(ctx);
                if (res) {
                    acted = true;
                } else {
                    action_error = std::move(res.error());
                }
            } catch (const std::exception& ex) {
                action_error = Str{"action threw: "} + ex.what();
            } catch (...) {
                action_error = "action threw unknown exception";
            }
            if (!acted) {
                record_failure(entry, action_error);
                continue;
            }

            if (entry.alive) {
                if (entry.spec.once) entry.fired_once = true;
                entry.last_fired_tick = ctx.tick;
            }
            ++report.fired_count;
            report.fired_ids.push_back(entry.spec.id);
        }
    } catch (...) {
        finish_dispatch();
        throw;
    }

    finish_dispatch();
    return report;
}

TriggerReport TriggerRegistry::fire(StrView event_name, PrototypeFieldMap data, u64 tick) {
    TriggerContext ctx{Str(event_name), tick, std::move(data), false};
    return fire(ctx);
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
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i));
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

} // namespace openbof3::sdk::modding
