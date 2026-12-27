#pragma once

// Three-tier unbounded stat pipeline over direct value structs with dirty-flag invalidation.
// Tier 1: BaseAttributes (unbounded i64/f64 base values).
// Tier 2: StatModifier / StatModifierList (inline per-character modifiers).
// Tier 3: ResolvedAttributes / ComputedStats (cached derived values, recomputed when dirty).

#include <engine/core/memory/small_vector.hpp>
#include <engine/core/strings.hpp>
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

inline constexpr u32 kStatusNone = 0u;
inline constexpr u32 kStatusKo = 1u << 0u;
inline constexpr u32 kStatusLowHp = 1u << 1u;
inline constexpr u32 kStatusAilmentMask = 0x0FFCu;
inline constexpr u32 kStatusPenaltyDrain = 1u << 12u;
inline constexpr u32 kStatusPenaltyDebuff = 1u << 13u;
inline constexpr u32 kAllNegativeStatusMask = kStatusAilmentMask | kStatusPenaltyDrain | kStatusPenaltyDebuff;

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

// Tier 1: unbounded base stats owned by any character or combatant.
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

// Compact 6-stat snapshot used for dragon transformation save/restore and growth previews.
struct PartyBaseStats {
    i64 max_hp = kDefaultBaseMaxHp;
    i64 max_ap = kDefaultBaseMaxAp;
    i64 power = kDefaultBaseStat;
    i64 defense = kDefaultBaseStat;
    i64 agility = kDefaultBaseStat;
    i64 intelligence = kDefaultBaseStat;

    [[nodiscard]] static constexpr PartyBaseStats FromBase(const BaseAttributes& base) noexcept {
        return PartyBaseStats{
            .max_hp = base.max_hp,
            .max_ap = base.max_ap,
            .power = base.power,
            .defense = base.defense,
            .agility = base.agility,
            .intelligence = base.intelligence,
        };
    }

    constexpr void ApplyTo(BaseAttributes& base) const noexcept {
        base.max_hp = max_hp;
        base.max_ap = max_ap;
        base.power = power;
        base.defense = defense;
        base.agility = agility;
        base.intelligence = intelligence;
    }

    [[nodiscard]] constexpr bool operator==(const PartyBaseStats&) const noexcept = default;
};

// Tier 2: stat modifier stored inline in StatModifierList.
struct StatModifier {
    ::core::StrID source_id{};
    StatKind stat = StatKind::Power;
    ModifierOp op = ModifierOp::Flat;
    f64 value = 0.0;
    i32 priority = 0;
    u32 remaining_turns = kPermanentTurns;
};

struct StatModifierList {
    ::core::SmallVector<StatModifier, kInlineModifierCapacity> items{};

    void Add(const StatModifier& mod) { items.push_back(mod); }
    usize RemoveBySource(::core::StrID source_id) noexcept;
};

// Tier 3: cached resolved stats recomputed from BaseAttributes + modifiers.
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

using ComputedStats = ResolvedAttributes;

struct Vitals {
    i64 hp = kDefaultBaseMaxHp;
    i64 ap = kDefaultBaseMaxAp;

    [[nodiscard]] constexpr bool Alive() const noexcept { return hp > 0; }
};

struct PartyCondition {
    u32 status_mask = kStatusNone;
    i32 fatigue = 0;
    i64 willpower = 0;
    i64 max_willpower = 0;
    bool joined = true;
};

// Optional scaling policy applied when computing effective combat stats.
struct StatScalingConfig {
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i64 soft_cap = kUnboundStatCap;
};

// Appends a modifier to `list` and marks `dirty_stats` true.
void AttachModifier(StatModifierList& list, bool& dirty_stats, const StatModifier& mod);

// Removes all modifiers matching `source_id` from `list` and marks `dirty_stats` true.
usize DetachModifiersBySource(StatModifierList& list, bool& dirty_stats, ::core::StrID source_id);

// Computes ResolvedAttributes from BaseAttributes and a span or list of modifiers.
[[nodiscard]] ResolvedAttributes ComputeResolvedAttributes(const BaseAttributes& base, Span<const StatModifier> mods,
                                                           u64 next_revision = 0u);
[[nodiscard]] ResolvedAttributes ComputeResolvedAttributes(const BaseAttributes& base, const StatModifierList& mods,
                                                           u64 next_revision = 0u);

// Evaluates a stat through an optional StatScalingConfig curve (returns raw when uncapped).
[[nodiscard]] i64 EffectiveStatValue(const StatScalingConfig* cfg, i64 raw_value) noexcept;

// Recomputes `out_resolved` from `base` + `mods`, bumps revision, optionally clamps `vitals`,
// and clears `dirty_stats`.
void ResolveStats(const BaseAttributes& base, const StatModifierList& mods, ResolvedAttributes& out_resolved,
                  Vitals* vitals = nullptr, bool* dirty_stats = nullptr);

} // namespace bof3::party
