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

Expected<void, Str> TriggerRegistry::register_trigger(TriggerSpec spec, TriggerCondition condition, ActionFn action) {
    if (spec.id.empty()) return std::unexpected(Str{"trigger id must not be empty"});
    if (spec.event_name.empty()) return std::unexpected(Str{"trigger event_name must not be empty"});
    if (!action) return std::unexpected(Str{"trigger action must not be empty"});

    if (trigger_to_event_.contains(spec.id)) {
        (void)unregister(spec.id);
    }

    const Str id_copy = spec.id;
    const Str event_copy = spec.event_name;
    EventBucket& bucket = buckets_[event_copy];
    bucket.entries.push_back(Entry{std::move(spec), std::move(condition), std::move(action), ++next_seq_, false, {}});
    bucket.dirty = true;
    trigger_to_event_.insert_or_assign(id_copy, event_copy);
    return {};
}

void TriggerRegistry::ensure_sorted(EventBucket& bucket) {
    if (!bucket.dirty) return;
    std::ranges::sort(bucket.entries, [](const Entry& a, const Entry& b) {
        if (a.spec.priority != b.spec.priority) return a.spec.priority < b.spec.priority;
        return a.seq < b.seq;
    });
    bucket.dirty = false;
}

TriggerReport TriggerRegistry::fire(TriggerContext& ctx) {
    TriggerReport report{};
    const auto it = buckets_.find(ctx.event_name);
    if (it == buckets_.end()) return report;

    EventBucket& bucket = it->second;
    ensure_sorted(bucket);

    auto record_failure = [&](const Entry& entry, StrView message) {
        TriggerFailure fail{entry.spec.id, entry.spec.mod_id, ctx.event_name, Str(message)};
        if (error_sink_) error_sink_(fail);
        report.failures.push_back(std::move(fail));
    };

    for (Entry& entry : bucket.entries) {
        if (!entry.spec.enabled) continue;
        if (entry.spec.once && entry.fired_once) continue;
        if (entry.spec.cooldown_ticks > 0 && entry.last_fired_tick.has_value() && ctx.tick >= *entry.last_fired_tick &&
            (ctx.tick - *entry.last_fired_tick) < static_cast<u64>(entry.spec.cooldown_ticks)) {
            continue;
        }

        ++report.evaluated_count;
        bool matched = false;
        try {
            matched = entry.condition.evaluate(ctx);
        } catch (const std::exception& ex) {
            record_failure(entry, Str{"condition threw: "} + ex.what());
            continue;
        } catch (...) {
            record_failure(entry, "condition threw unknown exception");
            continue;
        }

        if (!matched) continue;

        try {
            auto res = entry.action(ctx);
            if (!res) {
                record_failure(entry, res.error());
                continue;
            }
            if (entry.spec.once) entry.fired_once = true;
            entry.last_fired_tick = ctx.tick;
            ++report.fired_count;
            report.fired_ids.push_back(entry.spec.id);
        } catch (const std::exception& ex) {
            record_failure(entry, Str{"action threw: "} + ex.what());
        } catch (...) {
            record_failure(entry, "action threw unknown exception");
        }
    }
    return report;
}

TriggerReport TriggerRegistry::fire(StrView event_name, PrototypeFieldMap data, u64 tick) {
    TriggerContext ctx{Str(event_name), tick, std::move(data), false};
    return fire(ctx);
}

bool TriggerRegistry::unregister(StrView trigger_id) {
    const auto idx = trigger_to_event_.find(Str(trigger_id));
    if (idx == trigger_to_event_.end()) return false;
    const auto b_it = buckets_.find(idx->second);
    if (b_it != buckets_.end()) {
        std::erase_if(b_it->second.entries, [&](const Entry& e) { return e.spec.id == trigger_id; });
    }
    trigger_to_event_.erase(idx);
    return true;
}

usize TriggerRegistry::unregister_mod(StrView mod_id) {
    usize removed = 0;
    for (auto& [_, bucket] : buckets_) {
        for (const Entry& e : bucket.entries) {
            if (e.spec.mod_id == mod_id) {
                trigger_to_event_.erase(e.spec.id);
                ++removed;
            }
        }
        std::erase_if(bucket.entries, [&](const Entry& e) { return e.spec.mod_id == mod_id; });
    }
    return removed;
}

bool TriggerRegistry::set_enabled(StrView trigger_id, bool enabled) {
    const auto idx = trigger_to_event_.find(Str(trigger_id));
    if (idx == trigger_to_event_.end()) return false;
    const auto b_it = buckets_.find(idx->second);
    if (b_it == buckets_.end()) return false;
    for (Entry& e : b_it->second.entries) {
        if (e.spec.id == trigger_id) {
            e.spec.enabled = enabled;
            return true;
        }
    }
    return false;
}

bool TriggerRegistry::reset(StrView trigger_id) {
    const auto idx = trigger_to_event_.find(Str(trigger_id));
    if (idx == trigger_to_event_.end()) return false;
    const auto b_it = buckets_.find(idx->second);
    if (b_it == buckets_.end()) return false;
    for (Entry& e : b_it->second.entries) {
        if (e.spec.id == trigger_id) {
            e.fired_once = false;
            e.last_fired_tick.reset();
            return true;
        }
    }
    return false;
}

usize TriggerRegistry::count() const noexcept {
    return trigger_to_event_.size();
}

usize TriggerRegistry::count_for_event(StrView event_name) const noexcept {
    const auto it = buckets_.find(Str(event_name));
    return it != buckets_.end() ? it->second.entries.size() : 0u;
}

void TriggerRegistry::clear() {
    buckets_.clear();
    trigger_to_event_.clear();
}

} // namespace openbof3::sdk::modding
