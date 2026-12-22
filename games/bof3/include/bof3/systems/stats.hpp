#pragma once

// Three-tier unbounded stat pipeline backed by EnTT 4.0 entt::reactive storages.
// Tier 1: BaseAttributes (unbounded i64/f64 base values).
// Tier 2: StatModifier (child entities or inline StatModifierList).
// Tier 3: ResolvedAttributes (cached derived values, recomputed on dirty entities).

#include <engine/base/containers/small_vector.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/scaling_math.hpp>

#include <entt/entity/registry.hpp>

namespace bof3::systems {

constexpr i64 kDefaultLevel = 1;
constexpr i64 kDefaultBaseMaxHp = 100;
constexpr i64 kDefaultBaseMaxAp = 20;
constexpr i64 kDefaultBaseStat = 10;
constexpr i64 kDefaultBaseLuck = 5;
constexpr f64 kDefaultCritRatePct = 5.0;
constexpr f64 kDefaultEvasionPct = 5.0;
constexpr f64 kDefaultAccuracyPct = 95.0;
constexpr f64 kDefaultAtbThreshold = 100.0;
constexpr i64 kUnboundStatCap = 0;
constexpr u32 kPermanentTurns = 0u;
constexpr usize kInlineModifierCapacity = 8u;

enum class StatKind : u8 {
    MaxHp = 0,
    MaxAp,
    Power,
    Defense,
    Agility,
    Intelligence,
    Luck,
    CritRate,
    Evasion,
    Accuracy,
    Count,
};

enum class ModifierOp : u8 {
    Flat = 0,
    PercentAdd,
    PercentMul,
    Override,
};

// Tier 1: unbounded base stats owned by any combatant or actor entity.
struct BaseAttributes {
    i64 level = kDefaultLevel;
    i64 max_hp = kDefaultBaseMaxHp;
    i64 max_ap = kDefaultBaseMaxAp;
    i64 power = kDefaultBaseStat;
    i64 defense = kDefaultBaseStat;
    i64 agility = kDefaultBaseStat;
    i64 intelligence = kDefaultBaseStat;
    i64 luck = kDefaultBaseLuck;
    f64 crit_rate = kDefaultCritRatePct;
    f64 evasion = kDefaultEvasionPct;
    f64 accuracy = kDefaultAccuracyPct;

    [[nodiscard]] f64 get(StatKind kind) const noexcept;
    void set(StatKind kind, f64 value) noexcept;
};

// Tier 2: stat modifier usable either inline (in StatModifierList) or on a child entity.
struct StatModifier {
    core::StrID source_id{};
    entt::entity owner = entt::null;
    StatKind stat = StatKind::Power;
    ModifierOp op = ModifierOp::Flat;
    f64 value = 0.0;
    i32 priority = 0;
    u32 remaining_turns = kPermanentTurns;
};

struct StatModifierList {
    core::SmallVector<StatModifier, kInlineModifierCapacity> items;
};

// Tier 3: cached resolved stats recomputed reactively from BaseAttributes + modifiers.
struct ResolvedAttributes {
    i64 level = kDefaultLevel;
    i64 max_hp = kDefaultBaseMaxHp;
    i64 max_ap = kDefaultBaseMaxAp;
    i64 power = kDefaultBaseStat;
    i64 defense = kDefaultBaseStat;
    i64 agility = kDefaultBaseStat;
    i64 intelligence = kDefaultBaseStat;
    i64 luck = kDefaultBaseLuck;
    f64 crit_rate = kDefaultCritRatePct;
    f64 evasion = kDefaultEvasionPct;
    f64 accuracy = kDefaultAccuracyPct;
    u64 revision = 0u;

    [[nodiscard]] f64 get(StatKind kind) const noexcept;
    void set(StatKind kind, f64 value) noexcept;
};

struct Vitals {
    i64 hp = kDefaultBaseMaxHp;
    i64 ap = kDefaultBaseMaxAp;
    f64 atb = 0.0;
    f64 atb_threshold = kDefaultAtbThreshold;

    [[nodiscard]] constexpr bool alive() const noexcept { return hp > 0; }
};

// Optional registry.ctx() scaling policy applied when computing effective combat stats.
struct StatScalingConfig {
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i64 soft_cap = kUnboundStatCap;
};

constexpr core::StrID kStatsDirtyReactiveId{"bof3.systems.stats_dirty"};

// Idempotently connects EnTT 4.0 reactive storages and StatModifier signals.
void register_stat_reactors(entt::registry& reg);

// Marks an actor entity for ResolvedAttributes recomputation on the next resolve pass.
void mark_stats_dirty(entt::registry& reg, entt::entity entity);

// Attaches a child-entity StatModifier targeting owner and returns the modifier entity.
entt::entity attach_modifier(entt::registry& reg, entt::entity owner, const StatModifier& mod);

// Removes all inline and child-entity modifiers matching source_id from owner.
void detach_modifiers_by_source(entt::registry& reg, entt::entity owner, core::StrID source_id);

// Computes ResolvedAttributes for one entity without draining the dirty queue.
[[nodiscard]] ResolvedAttributes compute_resolved_attributes(const entt::registry& reg, entt::entity entity);

// Evaluates a stat through the active StatScalingConfig curve (returns raw when uncapped).
[[nodiscard]] i64 effective_stat_value(const entt::registry& reg, i64 raw_value);

// Drains dirty entities in the reactive storage, updates ResolvedAttributes, clamps Vitals,
// and returns the number of entities recomputed.
usize resolve_dirty_stats(entt::registry& reg);

} // namespace bof3::systems
