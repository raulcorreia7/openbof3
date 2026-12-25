#pragma once

// Declarative, priority-ordered TriggerRegistry (event + condition + action) with
// one-shot support, tick cooldowns, composable data-driven predicates, error isolation,
// and per-mod trigger identity. Bare id APIs require an unambiguous owner; scoped APIs
// address (mod_id, trigger_id) explicitly.

#include <engine/core/memory/heap_box.hpp>
#include <openbof/modding/prototype_registry.hpp>
#include <openbof/modding/string_map.hpp>
#include <openbof/sdk/types.hpp>

#include <concepts>
#include <functional>
#include <utility>
#include <vector>

namespace openbof::modding {

struct TriggerContext {
    Str event_name;
    u64 tick = 0;
    PrototypeFieldMap data;
    bool handled = false;
};

struct TriggerCondition {
    enum class Kind : u8 {
        Always = 0,
        FieldExists,
        FieldEquals,
        FieldNotEquals,
        FieldGte,
        FieldLte,
        AllOf,
        AnyOf,
        Not,
        Custom,
    };

    using PredicateFn = std::function<bool(const TriggerContext&)>;

    Kind kind = Kind::Always;
    Str field;
    PrototypeValue expected{};
    f64 threshold = 0.0;
    std::vector<TriggerCondition> children;
    PredicateFn custom_fn;

    [[nodiscard]] static TriggerCondition Always();
    [[nodiscard]] static TriggerCondition FieldExists(Str field_name);
    [[nodiscard]] static TriggerCondition FieldEquals(Str field_name, PrototypeValue value);
    [[nodiscard]] static TriggerCondition FieldNotEquals(Str field_name, PrototypeValue value);
    [[nodiscard]] static TriggerCondition FieldGte(Str field_name, f64 min_val);
    [[nodiscard]] static TriggerCondition FieldLte(Str field_name, f64 max_val);
    [[nodiscard]] static TriggerCondition AllOf(std::vector<TriggerCondition> conditions);
    [[nodiscard]] static TriggerCondition AnyOf(std::vector<TriggerCondition> conditions);
    [[nodiscard]] static TriggerCondition Negate(TriggerCondition child);
    [[nodiscard]] static TriggerCondition Custom(PredicateFn fn);

    [[nodiscard]] bool Evaluate(const TriggerContext& ctx) const;
};

struct TriggerSpec {
    Str id;
    Str mod_id = "native";
    Str event_name;
    i32 priority = 0;
    bool once = false;
    u32 cooldown_ticks = 0;
    bool enabled = true;
};

struct TriggerFailure {
    Str trigger_id;
    Str mod_id;
    Str event_name;
    Str message;
};

struct TriggerReport {
    usize evaluated_count = 0;
    usize fired_count = 0;
    std::vector<Str> fired_ids;
    std::vector<TriggerFailure> failures;

    [[nodiscard]] bool Ok() const noexcept { return failures.empty(); }
};

class TriggerRegistry {
public:
    using ActionFn = std::function<Expected<void, Str>(TriggerContext&)>;
    using VoidActionFn = std::function<void(TriggerContext&)>;
    using ErrorSink = std::function<void(const TriggerFailure&)>;

    TriggerRegistry();
    ~TriggerRegistry();
    TriggerRegistry(const TriggerRegistry&) = delete;
    TriggerRegistry& operator=(const TriggerRegistry&) = delete;
    TriggerRegistry(TriggerRegistry&&) noexcept;
    TriggerRegistry& operator=(TriggerRegistry&&) noexcept;

    [[nodiscard]] Expected<void, Str> RegisterTrigger(TriggerSpec spec, TriggerCondition condition, ActionFn action);

    template <class Fn>
        requires std::invocable<Fn&, TriggerContext&> && std::same_as<std::invoke_result_t<Fn&, TriggerContext&>, void>
    [[nodiscard]] Expected<void, Str> RegisterTrigger(TriggerSpec spec, TriggerCondition condition, Fn action) {
        ActionFn wrapped = [cb = std::move(action)](TriggerContext& ctx) mutable -> Expected<void, Str> {
            cb(ctx);
            return {};
        };
        return RegisterTrigger(std::move(spec), std::move(condition), std::move(wrapped));
    }

    TriggerReport Fire(TriggerContext& ctx);
    TriggerReport Fire(StrView event_name, PrototypeFieldMap data = {}, u64 tick = 0);

    bool Unregister(StrView trigger_id);
    usize UnregisterMod(StrView mod_id);
    [[nodiscard]] u64 CurrentSeq() const noexcept { return m_next_seq; }
    usize UnregisterModBefore(StrView mod_id, u64 max_seq);
    usize UnregisterModAfter(StrView mod_id, u64 min_seq);
    bool SetEnabled(StrView trigger_id, bool enabled);
    bool Reset(StrView trigger_id);

    // Scoped identities let different mods (and native) use the same trigger id.
    bool Unregister(StrView mod_id, StrView trigger_id);
    bool UnregisterScoped(StrView mod_id, StrView trigger_id);
    bool SetEnabled(StrView mod_id, StrView trigger_id, bool enabled);
    bool SetEnabledScoped(StrView mod_id, StrView trigger_id, bool enabled);
    bool Reset(StrView mod_id, StrView trigger_id);
    bool ResetScoped(StrView mod_id, StrView trigger_id);

    [[nodiscard]] usize Count() const noexcept;
    [[nodiscard]] usize CountForEvent(StrView event_name) const noexcept;

    void SetErrorSink(ErrorSink sink) { m_error_sink = std::move(sink); }
    void clear();

private:
    struct Entry {
        TriggerSpec spec;
        TriggerCondition condition;
        ActionFn action;
        u64 seq = 0;
        bool fired_once = false;
        Opt<u64> last_fired_tick;
        bool alive = true;
    };

    struct EventBucket {
        std::vector<Entry> entries;
        bool dirty = false;
    };

    struct IdLookup {
        usize count = 0;
        Str mod_id;
    };

    struct TriggerIndex;

    static void EnsureSorted(EventBucket& bucket);
    [[nodiscard]] Entry* FindLiveEntry(StrView mod_id, StrView trigger_id);
    [[nodiscard]] Entry* FindAliveById(StrView trigger_id);
    void IndexEntry(const TriggerSpec& spec);
    void UnindexEntry(const TriggerSpec& spec);
    void FinishDispatch();

    StringMap<EventBucket> m_buckets;
    core::HeapBox<TriggerIndex> m_index;
    StringMap<IdLookup> m_id_lookup;
    std::vector<Entry> m_pending_entries;
    ErrorSink m_error_sink;
    u64 m_next_seq = 0;
    u32 m_dispatch_depth = 0;
    bool m_deferred_cleanup = false;
};

} // namespace openbof::modding
