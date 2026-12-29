#pragma once

#include <engine/sim/scaling/config.hpp>

#include <algorithm>
#include <array>

namespace sim::scaling {

[[nodiscard]] core::i64 SafeScale(core::i64 value, double factor, core::i64 min_floor, core::i64 max_ceiling) noexcept;
[[nodiscard]] double EvalLevelRatio(int target_level, int base_level, double exponent,
                                    const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] constexpr double EvalHyperbolicCap(double raw, double max_cap, double half_k) noexcept {
    return (raw <= 0.0 || max_cap <= 0.0 || half_k <= 0.0) ? 0.0 : max_cap * (raw / (raw + half_k));
}

[[nodiscard]] double EvalHyperbolicBonus(double stat, double max_bonus_pct, double half_k,
                                         core::i32 slider_pct = kPercent) noexcept;
[[nodiscard]] core::i64 EvalOpposedRatio(double atk, double def, core::i32 slider_pct, core::i64 min_pct,
                                         core::i64 max_pct) noexcept;

struct WorldTierProfile {
    int tier = kWorldTierNeutral;
    int enemy_level_bias = 0;
    double hp_mult = 1.0;
    double ap_mult = 1.0;
    double core_mult = 1.0;
    double def_mult = 1.0;
    double agi_mult = 1.0;
    double ability_mult = 1.0;
    double exp_mult = 1.0;
    double currency_mult = 1.0;
    int pack_delta = 0;
    int rate_bonus_pct = 0;
    double party_offense_mult = 1.0;
    double party_defense_mult = 1.0;
    double party_heal_mult = 1.0;
    core::i32 party_growth_bonus_pct = 0;
    double party_buff_bonus_pct = 0.0;
    core::i32 party_crit_bonus_pct = 0;
    double party_agi_mult = 1.0;
    double party_ap_cost_mult = 1.0;
};

[[nodiscard]] WorldTierProfile EvalWorldTierProfile(int raw_tier, int party_avg_level = 1,
                                                    int max_level = kMaxLevelClassic,
                                                    const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] double EvalEnemyReferenceStat(EnemyStatKind kind, int level,
                                            const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] double EvalEnemyStatLevelMult(core::i64 value, EnemyStatKind kind, int base_level, int effective_level,
                                            EnemyEncounterTier eff_tier,
                                            const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] constexpr int EffectivePartyEdgeForCurve(ScaleCurve curve, core::i32 setting_pct,
                                                       const ScalingConfig* config = nullptr) noexcept {
    if (setting_pct <= 0) {
        return 0;
    }
    if consteval {
        return (config != nullptr ? config->Curve(curve) : GetScaleCurveProfile(curve)).party_edge_pct;
    }
    return (config != nullptr ? *config : ActiveScalingConfig()).Curve(curve).party_edge_pct;
}

[[nodiscard]] int EvalWorldTierLevelBias(int raw_tier, int party_avg_level = 1) noexcept;
[[nodiscard]] int EvalDragonTrialTargetLevel(int base_level, int party_avg_level, int world_tier) noexcept;

[[nodiscard]] std::array<core::u8, kEncounterSlotCount> ApplySpawnChanceDelta(int delta) noexcept;
[[nodiscard]] std::array<core::u8, kEncounterSlotCount>
ComputeEncounterSpawnChances(int scaling_mode, int level_offset, int level_target, int party_avg_level,
                             int world_tier = kWorldTierNeutral, int enemy_pack_scaling = kEnemyPackOff) noexcept;
[[nodiscard]] int RollDynamicReinforcementCount(int world_tier, int enemy_pack_scaling, core::u64 battle_seed) noexcept;

// Overflow-safe pure scaling primitives.
[[nodiscard]] core::i64 ScalePercentRound(core::i64 value, core::i64 percent, core::i64 ceiling) noexcept;
[[nodiscard]] core::i64 ScalePercentRoundPositive(core::i64 value, core::i64 percent, core::i64 ceiling) noexcept;
[[nodiscard]] core::i32 PartyEdgePercent(core::i32 setting_pct) noexcept;
[[nodiscard]] core::i64 ApplyPartyFactor(core::i64 sym_val, core::i64 factor) noexcept;
[[nodiscard]] core::i64 ApplyPartyEdge(core::i64 sym_pct, bool is_party, core::i32 setting_pct) noexcept;
[[nodiscard]] core::i64 ApplyPartyDrainEdge(core::i64 sym_val, bool is_party, core::i32 setting_pct) noexcept;

// C1-smooth bounded stat curve: SoftCap on Off/Classic, linear + log-tail on scaled curves.
[[nodiscard]] core::i64 EvalEffectiveStat(core::i64 raw, core::i64 soft_cap, ScaleCurve curve,
                                          const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] constexpr core::i32 ResolvePartyEdgePct(ScaleCurve curve, core::i32 setting_pct,
                                                      core::i32 extra_edge_pct = 0, core::i32 comeback_pct = 0,
                                                      const ScalingConfig* config = nullptr) noexcept {
    if (setting_pct <= 0) {
        return 0;
    }
    const core::i32 total = EffectivePartyEdgeForCurve(curve, setting_pct, config) +
                            std::max<core::i32>(0, extra_edge_pct) + std::max<core::i32>(0, comeback_pct);
    return std::min(total, kPartyEdgeHardCapPct);
}

[[nodiscard]] core::i64 EvalBoundedStatBonusDelta(core::i64 raw_stat, core::i64 soft_cap, double max_bonus_pct,
                                                  double half_k, core::i32 setting_pct, ScaleCurve curve,
                                                  const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 EvalBoundedStatBonusPct(core::i64 raw_stat, core::i64 soft_cap, double max_bonus_pct,
                                                double half_k, core::i32 setting_pct, bool is_party, ScaleCurve curve,
                                                core::i32 extra_edge_pct = 0, core::i32 comeback_pct = 0,
                                                const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] constexpr core::i64 EnemyStatCap(EnemyStatKind kind) noexcept {
    if (kind == EnemyStatKind::Hp) {
        return kEnemyHpCap;
    }
    if (kind == EnemyStatKind::Ap) {
        return kEnemyApCap;
    }
    return kBattleStatCap;
}

[[nodiscard]] core::i64 EvalAbilityStatAxis(const CombatStatBlock& stats, AbilityStatAxis axis) noexcept;
[[nodiscard]] core::i64 EvalCompositeStat(const CombatStatBlock& stats, AbilityStatAxis primary,
                                          AbilityStatAxis secondary) noexcept;

[[nodiscard]] core::i64 EvalOpposedFactorPct(core::i64 atk_stat, core::i64 def_stat, core::i32 scaling_pct,
                                             ScaleCurve curve, const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 EvalTriageUrgencyPct(core::i64 hp, core::i64 max_hp) noexcept;

// 1. Enemy stats (HP/AP/Power/Defense/Agility/Intelligence).
struct EnemyStatScaleRequest {
    core::i64 value = 0;
    EnemyStatKind kind = EnemyStatKind::Hp;
    int base_level = 0;
    int effective_level = 0;
    int world_tier = kWorldTierNeutral;
    ScaleCurve curve = ScaleCurve::Off;
    bool at_sentinel = false;
    bool is_boss = false;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    int boss_scaling_mode = kBossScalingTiered;
    int party_avg_level = 0;
    int max_level = kMaxLevelClassic;
    int enemy_type = -1;
    int encounter_id = -1;
    EnemyFamily family = EnemyFamily::None;
    const ScalingConfig* config = nullptr;
    EnemyScalingOverride enemy_override{};
};

[[nodiscard]] constexpr int ResolvePartyAvgLevelForWorldTier(int party_avg_level, int effective_level) noexcept {
    if (party_avg_level > 0) {
        return party_avg_level;
    }
    return effective_level > 0 ? effective_level : 1;
}

[[nodiscard]] core::i64 ScaleEnemyStat(const EnemyStatScaleRequest& req) noexcept;

// 2. Ability damage & drains across all 15 semantic categories.
enum class AbilityScaleCategory : core::u8 {
    PhysicalAttack,
    HybridPhysical,
    MagicAttack,
    Dragon,
    Breath,
    DrainHp,
    DrainAp,
    Heal,
    Revive,
    PercentHp,
    InstantDeath,
    Status,
    StatChange,
    Cleanse,
    Utility,
};

struct AbilityScaleRequest {
    core::i64 value = 0;
    AbilityScaleCategory category = AbilityScaleCategory::Utility;
    CombatStatBlock attacker{};
    CombatStatBlock defender{};
    AbilityStatAxis primary_axis = AbilityStatAxis::None;
    AbilityStatAxis secondary_axis = AbilityStatAxis::None;
    core::i32 magic_int_scaling = 0;
    core::i32 skill_pwr_scaling = 0;
    int enemy_base_level = 0;
    int enemy_effective_level = 0;
    int world_tier = kWorldTierNeutral;
    bool is_party = false;
    bool is_boss = false;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    int boss_scaling_mode = kBossScalingTiered;
    ScaleCurve curve = ScaleCurve::Off;
    core::i32 extra_edge_pct = 0;
    core::i32 comeback_pct = 0;
    core::i64 cap = kDamageCapUncapped;
    int party_avg_level = 0;
    int max_level = kMaxLevelClassic;
    int enemy_type = -1;
    int encounter_id = -1;
    EnemyFamily family = EnemyFamily::None;
    const ScalingConfig* config = nullptr;
    EnemyScalingOverride enemy_override{};
};

// 3. Healing & revive amounts (sign-preserving for Heal vs undead and negative pool deltas).
struct HealScaleRequest {
    core::i64 value = 0;
    core::i64 caster_int = 0;
    core::i64 target_hp = 0;
    core::i64 target_max_hp = 0;
    core::i32 healing_int_scaling = 0;
    int enemy_base_level = 0;
    int enemy_effective_level = 0;
    int world_tier = kWorldTierNeutral;
    bool is_party = false;
    bool is_boss = false;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    int boss_scaling_mode = kBossScalingTiered;
    ScaleCurve curve = ScaleCurve::Off;
    core::i32 extra_edge_pct = 0;
    core::i32 comeback_pct = 0;
    core::i64 cap = kDamageCapUncapped;
    int party_avg_level = 0;
    int max_level = kMaxLevelClassic;
    bool allow_triage = true;
    int enemy_type = -1;
    int encounter_id = -1;
    EnemyFamily family = EnemyFamily::None;
    const ScalingConfig* config = nullptr;
    EnemyScalingOverride enemy_override{};
};

// 4. Combat items (offensive attack items, HP healing items, AP restore items).
enum class ItemEffectKind : core::u8 {
    Damage,
    HealHp,
    RestoreAp,
};

enum class ItemUseSource : core::u8 {
    Consumable = 0,
    WeaponEffect = 1,
    ArmorEffect = 2,
    AccessoryEffect = 3,
};

struct ItemScaleRequest {
    core::i64 value = 0;
    ItemEffectKind kind = ItemEffectKind::Damage;
    ItemUseSource source = ItemUseSource::Consumable;
    core::i64 user_int = 0;
    core::i64 user_pwr = 0;
    core::i64 defender_int = 0;
    core::i64 target_hp = 0;
    core::i64 target_max_pool = 0;
    core::i32 magic_int_scaling = 0;
    core::i32 healing_int_scaling = 0;
    int enemy_base_level = 0;
    int enemy_effective_level = 0;
    int world_tier = kWorldTierNeutral;
    bool is_party = false;
    bool is_boss = false;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    int boss_scaling_mode = kBossScalingTiered;
    ScaleCurve curve = ScaleCurve::Off;
    core::i32 extra_edge_pct = 0;
    core::i32 comeback_pct = 0;
    core::i64 cap = kDamageCapUncapped;
    int party_avg_level = 0;
    int max_level = kMaxLevelClassic;
    const ScalingConfig* config = nullptr;
};

struct SpellCritRequest {
    core::i32 base_pct = 0;
    core::i64 caster_int = 0;
    core::i64 target_int = 0;
    core::i32 caster_phys_crit = 0;
    bool is_party = false;
    ScaleCurve curve = ScaleCurve::Off;
    core::i32 rng_bonus_pct = 0;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::i32 EvalSpellCritChancePct(const SpellCritRequest& req) noexcept;

struct PhysicalCritRequest {
    core::i64 raw_chance = 0;
    core::i64 atk_agi = 0;
    core::i64 def_agi = 0;
    core::i32 crit_agi_scaling = 0;
    bool is_party = false;
    bool is_reprisal = false;
    ScaleCurve curve = ScaleCurve::Off;
    int world_tier = kWorldTierNeutral;
    core::i32 rng_bonus_pct = 0;
    int party_avg_level = 1;
    int max_level = kMaxLevelClassic;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::i32 EvalPhysicalCritChancePct(const PhysicalCritRequest& req) noexcept;

[[nodiscard]] core::i64 ApplySpellCritDamage(core::i64 damage, core::i64 cap = kDamageCapUncapped,
                                             core::i64 crit_dmg_pct = kSpellCritDamagePercent) noexcept;

struct TurnRegenRequest {
    core::i64 raw_stat = 0;
    core::i32 battle_regen_percent = 0;
    bool is_party = true;
    bool is_hp = true;
    bool healing = true;
    bool is_boss = false;
    bool is_regen_specialist = false;
    ScaleCurve curve = ScaleCurve::Off;
    int world_tier = kWorldTierNeutral;
    core::i64 formation_mult_pct = kPercent;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::u64 EvalTurnRegenRateBp(const TurnRegenRequest& req) noexcept;
[[nodiscard]] core::i64 EvalTurnRegenPerRound(core::i64 max_val, const TurnRegenRequest& req) noexcept;

// 5. Rewards (enemy EXP/Currency, party EXP share, Currency payout, item count).
enum class RewardKind : core::u8 {
    EnemyExp,
    EnemyCurrency,
    ExpShare,
    CurrencyPayout,
    ItemCount,
};

struct RewardScaleRequest {
    RewardKind kind = RewardKind::ExpShare;
    core::i64 value = 0;
    core::i32 factor = kPercent;
    int base_level = 0;
    int effective_level = 0;
    int world_tier = kWorldTierNeutral;
    ScaleCurve curve = ScaleCurve::Off;
    core::i32 extra_edge_pct = 0;
    core::i64 ceiling = kSafeRewardCeiling;
    bool is_boss = false;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    int boss_scaling_mode = kBossScalingTiered;
    int party_avg_level = 0;
    int max_level = kMaxLevelClassic;
    int enemy_type = -1;
    int encounter_id = -1;
    EnemyFamily family = EnemyFamily::None;
    const ScalingConfig* config = nullptr;
    EnemyScalingOverride enemy_override{};
};

[[nodiscard]] core::i64 ComposeScaleMultipliers(core::i64 base, core::i64 mult_pct_a, core::i64 mult_pct_b,
                                                core::i64 cap = kDamageCapUncapped) noexcept;

} // namespace sim::scaling
