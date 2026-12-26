#pragma once

// Three-tier unbounded stat pipeline backed by sim::DirtySet trackers.
// Tier 1: BaseAttributes (unbounded i64/f64 base values).
// Tier 2: StatModifier (child entities or inline StatModifierList).
// Tier 3: ResolvedAttributes (cached derived values, recomputed on dirty entities).

#include <engine/core/memory/small_vector.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/entity_store.hpp>
#include <engine/sim/scaling_math.hpp>

namespace bof3::party {

constexpr i64 kDefaultLevel = 1;
constexpr i64 kDefaultBaseMaxHp = 100;
constexpr i64 kDefaultBaseMaxAp = 20;
constexpr i64 kDefaultBaseStat = 10;
constexpr i64 kDefaultBaseLuck = 5;
constexpr f64 kDefaultCritRatePct = 5.0;
constexpr f64 kDefaultEvasionPct = 5.0;
constexpr f64 kDefaultAccuracyPct = 95.0;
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
    void Set(StatKind kind, f64 value) noexcept;
};

// Tier 2: stat modifier usable either inline (in StatModifierList) or on a child entity.
struct StatModifier {
    ::core::StrID source_id{};
    sim::Entity owner = sim::kNullEntity;
    StatKind stat = StatKind::Power;
    ModifierOp op = ModifierOp::Flat;
    f64 value = 0.0;
    i32 priority = 0;
    u32 remaining_turns = kPermanentTurns;
};

struct StatModifierList {
    ::core::SmallVector<StatModifier, kInlineModifierCapacity> items;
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
    void Set(StatKind kind, f64 value) noexcept;
};

struct Vitals {
    i64 hp = kDefaultBaseMaxHp;
    i64 ap = kDefaultBaseMaxAp;

    [[nodiscard]] constexpr bool Alive() const noexcept { return hp > 0; }
};

// Optional registry.ctx() scaling policy applied when computing effective combat stats.
struct StatScalingConfig {
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i64 soft_cap = kUnboundStatCap;
};

using ::core::operator""_id;
constexpr ::core::StrID kStatsDirtyReactiveId = "bof3.systems.stats_dirty"_id;

// Idempotently connects EntityStore 4.0 reactive storages and StatModifier signals.
void RegisterStatReactors(sim::EntityStore& reg);

// Marks an actor entity for ResolvedAttributes recomputation on the next resolve pass.
void MarkStatsDirty(sim::EntityStore& reg, sim::Entity entity);

// Attaches a child-entity StatModifier targeting owner and returns the modifier entity.
sim::Entity AttachModifier(sim::EntityStore& reg, sim::Entity owner, const StatModifier& mod);

// Removes all inline and child-entity modifiers matching source_id from owner.
void DetachModifiersBySource(sim::EntityStore& reg, sim::Entity owner, ::core::StrID source_id);

// Computes ResolvedAttributes for one entity without draining the dirty queue.
[[nodiscard]] ResolvedAttributes ComputeResolvedAttributes(const sim::EntityStore& reg, sim::Entity entity);

// Evaluates a stat through the active StatScalingConfig curve (returns raw when uncapped).
[[nodiscard]] i64 EffectiveStatValue(const sim::EntityStore& reg, i64 raw_value);

// Drains dirty entities in the reactive storage, updates ResolvedAttributes, clamps Vitals,
// and returns the number of entities recomputed.
usize ResolveDirtyStats(sim::EntityStore& reg);

} // namespace bof3::party
