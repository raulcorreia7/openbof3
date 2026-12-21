#pragma once

// Declarative, priority-ordered TriggerRegistry (event + condition + action) with
// one-shot support, tick cooldowns, composable data-driven predicates, error isolation,
// and per-mod trigger identity. Bare id APIs require an unambiguous owner; scoped APIs
// address (mod_id, trigger_id) explicitly.

#include <openbof3/modding/prototype_registry.hpp>
#include <openbof3/sdk/types.hpp>

#include <ankerl/unordered_dense.h>
#include <concepts>
#include <functional>
#include <utility>
#include <vector>

namespace openbof3::sdk::modding {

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

    [[nodiscard]] static TriggerCondition always();
    [[nodiscard]] static TriggerCondition field_exists(Str field_name);
    [[nodiscard]] static TriggerCondition field_equals(Str field_name, PrototypeValue value);
    [[nodiscard]] static TriggerCondition field_not_equals(Str field_name, PrototypeValue value);
    [[nodiscard]] static TriggerCondition field_gte(Str field_name, f64 min_val);
    [[nodiscard]] static TriggerCondition field_lte(Str field_name, f64 max_val);
    [[nodiscard]] static TriggerCondition all_of(std::vector<TriggerCondition> conditions);
    [[nodiscard]] static TriggerCondition any_of(std::vector<TriggerCondition> conditions);
    [[nodiscard]] static TriggerCondition negate(TriggerCondition child);
    [[nodiscard]] static TriggerCondition custom(PredicateFn fn);

    [[nodiscard]] bool evaluate(const TriggerContext& ctx) const;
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

    [[nodiscard]] bool ok() const noexcept { return failures.empty(); }
};

class TriggerRegistry {
public:
    using ActionFn = std::function<Expected<void, Str>(TriggerContext&)>;
    using VoidActionFn = std::function<void(TriggerContext&)>;
    using ErrorSink = std::function<void(const TriggerFailure&)>;

    TriggerRegistry() = default;

    [[nodiscard]] Expected<void, Str> register_trigger(TriggerSpec spec, TriggerCondition condition, ActionFn action);

    template <class Fn>
        requires std::invocable<Fn&, TriggerContext&> && std::same_as<std::invoke_result_t<Fn&, TriggerContext&>, void>
    [[nodiscard]] Expected<void, Str> register_trigger(TriggerSpec spec, TriggerCondition condition, Fn action) {
        ActionFn wrapped = [cb = std::move(action)](TriggerContext& ctx) mutable -> Expected<void, Str> {
            cb(ctx);
            return {};
        };
        return register_trigger(std::move(spec), std::move(condition), std::move(wrapped));
    }

    TriggerReport fire(TriggerContext& ctx);
    TriggerReport fire(StrView event_name, PrototypeFieldMap data = {}, u64 tick = 0);

    bool unregister(StrView trigger_id);
    usize unregister_mod(StrView mod_id);
    bool set_enabled(StrView trigger_id, bool enabled);
    bool reset(StrView trigger_id);

    // Scoped identities let different mods (and native) use the same trigger id.
    bool unregister(StrView mod_id, StrView trigger_id);
    bool unregister_scoped(StrView mod_id, StrView trigger_id);
    bool set_enabled(StrView mod_id, StrView trigger_id, bool enabled);
    bool set_enabled_scoped(StrView mod_id, StrView trigger_id, bool enabled);
    bool reset(StrView mod_id, StrView trigger_id);
    bool reset_scoped(StrView mod_id, StrView trigger_id);

    [[nodiscard]] usize count() const noexcept;
    [[nodiscard]] usize count_for_event(StrView event_name) const noexcept;

    void set_error_sink(ErrorSink sink) { error_sink_ = std::move(sink); }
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

    using TriggerKey = std::pair<Str, Str>;

    struct TransparentStrHash {
        using is_transparent = void;
        using is_avalanching = void;
        [[nodiscard]] u64 operator()(StrView sv) const noexcept { return ankerl::unordered_dense::hash<StrView>{}(sv); }
    };
    struct TransparentStrEqual {
        using is_transparent = void;
        [[nodiscard]] bool operator()(StrView a, StrView b) const noexcept { return a == b; }
    };

    static void ensure_sorted(EventBucket& bucket);
    [[nodiscard]] Entry* find_live_entry(StrView mod_id, StrView trigger_id);
    [[nodiscard]] Entry* find_alive_by_id(StrView trigger_id);
    void index_entry(const TriggerSpec& spec);
    void unindex_entry(const TriggerSpec& spec);
    void finish_dispatch();

    ankerl::unordered_dense::map<Str, EventBucket, TransparentStrHash, TransparentStrEqual> buckets_;
    ankerl::unordered_dense::map<TriggerKey, Str> trigger_to_event_;
    ankerl::unordered_dense::map<Str, IdLookup, TransparentStrHash, TransparentStrEqual> id_lookup_;
    std::vector<Entry> pending_entries_;
    ErrorSink error_sink_;
    u64 next_seq_ = 0;
    u32 dispatch_depth_ = 0;
    bool deferred_cleanup_ = false;
};

} // namespace openbof3::sdk::modding
