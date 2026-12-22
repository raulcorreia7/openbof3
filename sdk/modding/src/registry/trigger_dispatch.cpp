#include <openbof/modding/trigger_registry.hpp>

#include <algorithm>
#include <exception>
#include <utility>

namespace openbof::modding {

namespace {

template <class EntryT> [[nodiscard]] bool IsEntryEligible(const EntryT& entry, u64 tick) noexcept {
    if (!entry.alive || !entry.spec.enabled) return false;
    if (entry.spec.once && entry.fired_once) return false;
    if (entry.spec.cooldown_ticks > 0 && entry.last_fired_tick.has_value() && tick >= *entry.last_fired_tick &&
        (tick - *entry.last_fired_tick) < static_cast<u64>(entry.spec.cooldown_ticks)) {
        return false;
    }
    return true;
}

[[nodiscard]] Opt<bool> TryEvaluateCondition(const TriggerCondition& condition, const TriggerContext& ctx,
                                             Str& error_out) {
    try {
        return condition.Evaluate(ctx);
    } catch (const std::exception& ex) {
        error_out = Str{"condition threw: "} + ex.what();
    } catch (...) {
        error_out = "condition threw unknown exception";
    }
    return std::nullopt;
}

template <class ActionT> [[nodiscard]] bool TryRunAction(const ActionT& action, TriggerContext& ctx, Str& error_out) {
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
void RecordTriggerFailure(const TriggerRegistry::ErrorSink& error_sink, TriggerReport& report, const EntryT& entry,
                          StrView event_name, StrView message) {
    TriggerFailure fail{entry.spec.id, entry.spec.mod_id, Str(event_name), Str(message)};
    if (error_sink) error_sink(fail);
    report.failures.push_back(std::move(fail));
}

} // namespace

void TriggerRegistry::EnsureSorted(EventBucket& bucket) {
    if (!bucket.dirty) return;
    std::ranges::sort(bucket.entries, [](const Entry& a, const Entry& b) {
        if (a.spec.priority != b.spec.priority) return a.spec.priority < b.spec.priority;
        if (a.spec.mod_id != b.spec.mod_id) return a.spec.mod_id < b.spec.mod_id;
        if (a.spec.id != b.spec.id) return a.spec.id < b.spec.id;
        return a.seq < b.seq;
    });
    bucket.dirty = false;
}

void TriggerRegistry::FinishDispatch() {
    if (m_dispatch_depth == 0) return;
    --m_dispatch_depth;
    if (m_dispatch_depth != 0) return;

    if (m_deferred_cleanup) {
        for (auto it = m_buckets.begin(); it != m_buckets.end();) {
            auto& entries = it->second.entries;
            std::erase_if(entries, [](const Entry& entry) { return !entry.alive; });
            if (entries.empty()) {
                it = m_buckets.erase(it);
            } else {
                ++it;
            }
        }
        m_deferred_cleanup = false;
    }

    for (Entry& entry : m_pending_entries) {
        if (!entry.alive) continue;
        EventBucket& bucket = m_buckets[entry.spec.event_name];
        bucket.entries.push_back(std::move(entry));
        bucket.dirty = true;
    }
    m_pending_entries.clear();
}

TriggerReport TriggerRegistry::Fire(TriggerContext& ctx) {
    TriggerReport report{};
    const auto it = m_buckets.find(ctx.event_name);
    if (it == m_buckets.end()) return report;

    ++m_dispatch_depth;
    try {
        EventBucket& bucket = it->second;
        EnsureSorted(bucket);

        for (Entry& entry : bucket.entries) {
            if (!IsEntryEligible(entry, ctx.tick)) continue;

            ++report.evaluated_count;
            Str error_message;
            const auto matched = TryEvaluateCondition(entry.condition, ctx, error_message);
            if (!matched.has_value()) {
                RecordTriggerFailure(m_error_sink, report, entry, ctx.event_name, error_message);
                continue;
            }
            if (!*matched || !entry.alive) continue;

            if (!TryRunAction(entry.action, ctx, error_message)) {
                RecordTriggerFailure(m_error_sink, report, entry, ctx.event_name, error_message);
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
        FinishDispatch();
        throw;
    }

    FinishDispatch();
    return report;
}

TriggerReport TriggerRegistry::Fire(StrView event_name, PrototypeFieldMap data, u64 tick) {
    TriggerContext ctx{Str(event_name), tick, std::move(data), false};
    return Fire(ctx);
}

} // namespace openbof::modding
