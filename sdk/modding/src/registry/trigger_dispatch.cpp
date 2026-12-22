#include <openbof/modding/trigger_registry.hpp>

#include <algorithm>
#include <exception>
#include <utility>

namespace openbof::modding {

namespace {

template <class EntryT> [[nodiscard]] bool is_entry_eligible(const EntryT& entry, u64 tick) noexcept {
    if (!entry.alive || !entry.spec.enabled) return false;
    if (entry.spec.once && entry.fired_once) return false;
    if (entry.spec.cooldown_ticks > 0 && entry.last_fired_tick.has_value() && tick >= *entry.last_fired_tick &&
        (tick - *entry.last_fired_tick) < static_cast<u64>(entry.spec.cooldown_ticks)) {
        return false;
    }
    return true;
}

[[nodiscard]] Opt<bool> try_evaluate_condition(const TriggerCondition& condition, const TriggerContext& ctx,
                                               Str& error_out) {
    try {
        return condition.evaluate(ctx);
    } catch (const std::exception& ex) {
        error_out = Str{"condition threw: "} + ex.what();
    } catch (...) {
        error_out = "condition threw unknown exception";
    }
    return std::nullopt;
}

template <class ActionT> [[nodiscard]] bool try_run_action(const ActionT& action, TriggerContext& ctx, Str& error_out) {
    try {
        auto res = action(ctx);
        if (res) return true;
        error_out = std::move(res.error());
    } catch (const std::exception& ex) {
        error_out = Str{"action threw: "} + ex.what();
    } catch (...) {
        error_out = "action threw unknown exception";
    }
    return false;
}

template <class EntryT>
void record_trigger_failure(const TriggerRegistry::ErrorSink& error_sink, TriggerReport& report, const EntryT& entry,
                            StrView event_name, StrView message) {
    TriggerFailure fail{entry.spec.id, entry.spec.mod_id, Str(event_name), Str(message)};
    if (error_sink) error_sink(fail);
    report.failures.push_back(std::move(fail));
}

} // namespace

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

        for (Entry& entry : bucket.entries) {
            if (!is_entry_eligible(entry, ctx.tick)) continue;

            ++report.evaluated_count;
            Str error_message;
            const auto matched = try_evaluate_condition(entry.condition, ctx, error_message);
            if (!matched.has_value()) {
                record_trigger_failure(error_sink_, report, entry, ctx.event_name, error_message);
                continue;
            }
            if (!*matched || !entry.alive) continue;

            if (!try_run_action(entry.action, ctx, error_message)) {
                record_trigger_failure(error_sink_, report, entry, ctx.event_name, error_message);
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

} // namespace openbof::modding
