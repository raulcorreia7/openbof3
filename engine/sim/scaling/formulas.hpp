#pragma once

#include <engine/sim/scaling/config.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace sim::scaling {
[[nodiscard]] inline double EvalEffectiveGrowthLevel(double lvl) noexcept {
    return DefaultScalingConfig().EffectiveGrowthLevel(lvl);
}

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

[[nodiscard]] core::i64 ScalePlayerLevelUpGain(core::i64 gain, ScaleCurve curve, int world_tier = kWorldTierNeutral,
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

[[nodiscard]] int AreaPresetOffset(int mode, bool& matched) noexcept;
[[nodiscard]] int AreaPresetOffset(int mode) noexcept;

[[nodiscard]] int EvalWorldTierLevelBias(int raw_tier, int party_avg_level = 1) noexcept;
[[nodiscard]] int EvalDragonTrialTargetLevel(int base_level, int party_avg_level, int world_tier) noexcept;

struct DifficultyScalingState {
    int mode = kDifficultyModeOff;
    int world_tier = kWorldTierNeutral;
    int director = kDirectorOff;
    int monster_level_scaling = kAreaScalingOff;
    int monster_level_offset = kAreaScalingOffsetDefault;
    int monster_level_target = 0;

    [[nodiscard]] constexpr bool IsActive() const noexcept { return mode != kDifficultyModeOff; }

    [[nodiscard]] constexpr bool IsDragonTrial() const noexcept { return mode == kDifficultyModeDragonTrial; }

    [[nodiscard]] constexpr bool IsEnemyLevel() const noexcept { return mode == kDifficultyModeEnemyLevel; }
};

[[nodiscard]] DifficultyScalingState NormalizeDifficultyScalingState(DifficultyScalingState s) noexcept;
[[nodiscard]] DifficultyScalingState TransitionDifficultyMode(DifficultyScalingState s, int next_mode) noexcept;
[[nodiscard]] DifficultyScalingState TransitionDragonTrialTier(DifficultyScalingState s, int tier) noexcept;
[[nodiscard]] DifficultyScalingState TransitionDragonTrialDirector(DifficultyScalingState s, int director) noexcept;
[[nodiscard]] DifficultyScalingState TransitionEnemyLevelPreset(DifficultyScalingState s, int preset) noexcept;
[[nodiscard]] DifficultyScalingState TransitionEnemyLevelOffset(DifficultyScalingState s, int offset) noexcept;
[[nodiscard]] DifficultyScalingState TransitionEnemyLevelTarget(DifficultyScalingState s, int target) noexcept;
[[nodiscard]] int AreaScalingDelta(int scaling_mode, int level_offset, int level_target, int party_avg_level) noexcept;
[[nodiscard]] std::array<core::u8, kEncounterSlotCount> ApplySpawnChanceDelta(int delta) noexcept;
[[nodiscard]] std::array<core::u8, kEncounterSlotCount>
ComputeEncounterSpawnChances(int scaling_mode, int level_offset, int level_target, int party_avg_level,
                             int world_tier = kWorldTierNeutral, int enemy_pack_scaling = kEnemyPackOff) noexcept;
[[nodiscard]] int ComputeScalingScoutnforcementCount(int scaling_mode, int level_offset, int level_target,
                                                     int party_avg_level, int world_tier = kWorldTierNeutral,
                                                     int enemy_pack_scaling = kEnemyPackOff) noexcept;
[[nodiscard]] int RollDynamicReinforcementCount(int world_tier, int enemy_pack_scaling, core::u64 battle_seed) noexcept;
[[nodiscard]] int FieldRegenPresetPercent(int mode, bool& matched) noexcept;

[[nodiscard]] constexpr int FieldRegenModeForPercent(int percent) noexcept {
    for (const ModeValue& entry : kFieldStepRegenPresets) {
        if (entry.value == percent) {
            return entry.mode;
        }
    }
    return kFieldStepRegenCustom;
}

[[nodiscard]] int EffectiveFieldRegenPercent(int mode, int custom_percent) noexcept;

// Overflow-safe pure scaling primitives.
[[nodiscard]] core::i64 SoftCap(core::i64 raw, core::i64 soft_cap, core::i32 post_cap_efficiency_pct = 50,
                                core::i32 full = kPercent) noexcept;
[[nodiscard]] core::i64 MultiplyCapped(core::i64 value, core::i64 multiplier, core::i64 ceiling) noexcept;
[[nodiscard]] core::i64 ScalePercentRound(core::i64 value, core::i64 percent, core::i64 ceiling) noexcept;
[[nodiscard]] core::i64 ScalePercentRoundPositive(core::i64 value, core::i64 percent, core::i64 ceiling) noexcept;
[[nodiscard]] core::i32 PartyEdgePercent(core::i32 setting_pct) noexcept;
[[nodiscard]] core::i64 ApplyPartyFactor(core::i64 sym_val, core::i64 factor) noexcept;
[[nodiscard]] core::i64 ApplyPartyEdge(core::i64 sym_pct, bool is_party, core::i32 setting_pct) noexcept;
[[nodiscard]] core::i64 ApplyPartyDrainEdge(core::i64 sym_val, bool is_party, core::i32 setting_pct) noexcept;

// C1-smooth bounded stat curve: SoftCap on Off/Classic, linear + log-tail on scaled curves.
[[nodiscard]] core::i64 EvalEffectiveStat(core::i64 raw, core::i64 soft_cap, ScaleCurve curve,
                                          const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i32 EvalComebackBonusPct(core::i64 hp, core::i64 max_hp, bool is_party, ScaleCurve curve,
                                             const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 EvalTrueHit2RN(core::i64 pct) noexcept;
[[nodiscard]] core::i64 EvalTrueHitAboveHalf(core::i64 pct) noexcept;

enum class HitChanceMode : core::u8 {
    PhysicalOnEnemy = 0,
    EvadeOnParty = 1,
    Revive = 2,
    StatusOrAbility = 3,
    StatChangeDelta = 4,
};

struct HitChanceRequest {
    core::i64 raw_accuracy = kPercent;
    core::i64 atk_agi = 0;
    core::i64 def_agi = 0;
    core::i64 def_evasion = 0;
    core::i32 atk_level = 0;
    core::i32 def_level = 0;
    bool is_party_attacker = false;
    bool modern_rng = false;
    bool lucky_rng = false;
    ScaleCurve curve = ScaleCurve::Balanced;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::i64 EvalPhysicalHitChancePct(const HitChanceRequest& req) noexcept;

struct EvadeChanceRequest {
    core::i64 raw_evasion = 0;
    core::i64 atk_agi = 0;
    core::i64 def_agi = 0;
    core::i64 atk_accuracy = kPercent;
    bool is_party_defender = false;
    bool modern_rng = false;
    bool lucky_rng = false;
    ScaleCurve curve = ScaleCurve::Balanced;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::i64 EvalPhysicalEvadeChancePct(const EvadeChanceRequest& req) noexcept;

struct ReviveHitRequest {
    core::i64 raw_hit_pct = kReviveClassicHitPct;
    bool is_party_target = true;
    bool modern_rng = false;
    bool lucky_rng = false;
    bool scaling_active = false;
    ScaleCurve curve = ScaleCurve::Balanced;
};

[[nodiscard]] constexpr core::i64 EvalReviveHitChancePct(const ReviveHitRequest& req) noexcept {
    if (req.is_party_target && (req.modern_rng || req.lucky_rng || req.scaling_active)) {
        return kPercent;
    }
    return std::clamp<core::i64>(req.raw_hit_pct, 0, kPercent);
}

struct StatusHitRequest {
    core::i64 base_hit_pct = kPercent;
    core::i64 atk_int = 0;
    core::i64 def_int = 0;
    core::i64 resistance_pct = kPercent;
    bool same_side_helpful = false;
    bool is_party_caster = false;
    bool modern_rng = false;
    bool lucky_rng = false;
    ScaleCurve curve = ScaleCurve::Balanced;
    int world_tier = kWorldTierNeutral;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::i64 EvalStatusAbilityHitChancePct(const StatusHitRequest& req) noexcept;

struct StatChangeScaleRequest {
    core::i64 delta = 0;
    core::i64 atk_int = 0;
    core::i64 def_int = 0;
    bool is_party_caster = false;
    bool is_boss_target = false;
    bool scaling_active = false;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    ScaleCurve curve = ScaleCurve::Balanced;
    int world_tier = kWorldTierNeutral;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::i64 EvalStatChangeDelta(const StatChangeScaleRequest& req) noexcept;

[[nodiscard]] constexpr double EvalRationalMitigation(double stat, double k_scale) noexcept {
    if (stat <= 0.0 || k_scale <= 0.0) {
        return 0.0;
    }
    return stat / (stat + k_scale);
}

[[nodiscard]] constexpr bool ShouldRouteToHealScaling(OutcomeKind outcome) noexcept {
    return ScalingSystem::ShouldRouteToHeal(outcome);
}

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

[[nodiscard]] constexpr core::i32 ResolvePartyEdgePct(const ScalingContext& ctx, core::i32 setting_pct,
                                                      const ScalingConfig* config = nullptr) noexcept {
    return ResolvePartyEdgePct(ctx.curve, setting_pct, ctx.extra_edge_pct, ctx.comeback_pct, config);
}

[[nodiscard]] core::i64 EvalBoundedStatBonusDelta(core::i64 raw_stat, core::i64 soft_cap, double max_bonus_pct,
                                                  double half_k, core::i32 setting_pct, ScaleCurve curve,
                                                  const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 EvalBoundedStatBonusPct(core::i64 raw_stat, core::i64 soft_cap, double max_bonus_pct,
                                                double half_k, core::i32 setting_pct, bool is_party, ScaleCurve curve,
                                                core::i32 extra_edge_pct = 0, core::i32 comeback_pct = 0,
                                                const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 ScalePowerLaw(core::i64 value, core::i64 target_level, core::i64 base_level, double exponent,
                                      core::i64 floor_val, core::i64 ceiling,
                                      const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 ApplyLearnRatePercent(core::i64 denom, core::i32 pct) noexcept;
[[nodiscard]] core::i64 ApplyEscapeRatePercent(core::i64 value, core::i32 pct) noexcept;
[[nodiscard]] core::i64 ApplyStealRatePercent(core::i64 value, core::i32 pct) noexcept;
[[nodiscard]] core::u64 StepFixedPointPool(core::u64& acc, core::u64 step_fp, core::u64 scale, core::u64 current,
                                           core::u64 max_val, bool healing, core::u64 drain_floor) noexcept;

[[nodiscard]] constexpr double EnemyStatExponentForTier(EnemyStatKind kind, EnemyEncounterTier tier) noexcept {
    return DefaultScalingConfig().StatExponent(kind, tier);
}

[[nodiscard]] constexpr double BossDragonTrialStatMult(int tier, bool is_boss, EnemyStatKind kind,
                                                       int boss_scaling_mode = kBossScalingTiered) noexcept {
    return DefaultScalingConfig().BossDtStatMult(tier, is_boss, kind, boss_scaling_mode);
}

[[nodiscard]] constexpr core::i64 EnemyStatCap(EnemyStatKind kind) noexcept {
    if (kind == EnemyStatKind::Hp) {
        return kEnemyHpCap;
    }
    if (kind == EnemyStatKind::Ap) {
        return kEnemyApCap;
    }
    return kBattleStatCap;
}

[[nodiscard]] core::i64 ScaleEnemyAbilityPower(core::i64 value, int base_level, int effective_level, int curve, int cap,
                                               bool is_boss = false,
                                               EnemyEncounterTier tier = EnemyEncounterTier::Normal,
                                               int boss_scaling_mode = kBossScalingTiered,
                                               const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 EvalAbilityStatAxis(const CombatStatBlock& stats, AbilityStatAxis axis) noexcept;
[[nodiscard]] core::i64 EvalCompositeStat(const CombatStatBlock& stats, AbilityStatAxis primary,
                                          AbilityStatAxis secondary) noexcept;

[[nodiscard]] core::i64 EvalOpposedFactorPct(core::i64 atk_stat, core::i64 def_stat, core::i32 scaling_pct,
                                             ScaleCurve curve, const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 EvalTriageUrgencyPct(core::i64 hp, core::i64 max_hp) noexcept;

[[nodiscard]] constexpr core::i64 EvalEncounterDifficultyPct(int /*level_delta*/, int extra_pack_count) noexcept {
    if (extra_pack_count <= 0) {
        return kPercent;
    }
    const core::i64 pack_bonus = std::min<core::i64>(kDifficultyMaxPct - kPercent,
                                                     static_cast<core::i64>(extra_pack_count) * kDifficultyPackStepPct);
    return kPercent + pack_bonus;
}

[[nodiscard]] core::i64 ScaleEquipRegen(core::i64 value, core::i64 max_hp, core::i32 field_regen_pct,
                                        ScaleCurve curve = ScaleCurve::Balanced, int world_tier = kWorldTierNeutral,
                                        const ScalingConfig* config = nullptr) noexcept;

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

[[nodiscard]] core::i64 ScaleAbilityDamage(const AbilityScaleRequest& req) noexcept;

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

[[nodiscard]] core::i64 ScaleHealAmount(const HealScaleRequest& req) noexcept;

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

[[nodiscard]] core::i64 ScaleItemEffect(const ItemScaleRequest& req) noexcept;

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

// 5. Regeneration & attrition (turn regen, field step regen, equipment regen).
enum class RegenKind : core::u8 {
    Equipment,
    PoolStep,
};

struct RegenScaleRequest {
    RegenKind kind = RegenKind::Equipment;
    core::i64 value = 0;
    core::i64 max_pool = 0;
    core::i32 percent = 0;
    core::u64 current = 0U;
    core::u64 step_fp = 0U;
    core::u64 fp_scale = kFixedPointScale;
    bool healing = true;
    core::u64 drain_floor = 0U;
    core::u64* accumulator = nullptr;
    ScaleCurve curve = ScaleCurve::Balanced;
    int world_tier = kWorldTierNeutral;
    const ScalingConfig* config = nullptr;
};

[[nodiscard]] core::i64 ScaleRegenStep(const RegenScaleRequest& req) noexcept;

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

// 6. Field hazards (floor/trap damage, softened slightly for party).
struct HazardScaleRequest {
    core::i64 value = 0;
    core::i64 max_hp = 0;
    bool enemy_scaling_active = false;
    bool is_party = true;
    core::i32 edge_setting_pct = 0;
};

[[nodiscard]] core::i64 ScaleHazardDamage(const HazardScaleRequest& req) noexcept;

// 7. Rewards (enemy EXP/Currency, party EXP share, Currency payout, item count).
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

[[nodiscard]] core::i64 ScaleReward(const RewardScaleRequest& req) noexcept;

// 8. Economy prices (shop buy/sell, inn cost, AP cost, dragon AP cost).
enum class EconomyKind : core::u8 {
    ShopBuy,
    ShopSell,
    InnCost,
    ApCost,
    DragonApCost,
};

struct EconomyScaleRequest {
    EconomyKind kind = EconomyKind::ShopBuy;
    core::i64 value = 0;
    core::i32 percent = kPercent;
    core::i64 ceiling = kSafeRewardCeiling;
    double curve_mult = 1.0;
};

[[nodiscard]] core::i64 ScaleEconomyPrice(const EconomyScaleRequest& req) noexcept;

// 9. Adventure & minigame rates (casino payout, fairy build power, fishing bite chance, etc.).
enum class AdventureKind : core::u8 {
    CasinoPayout,
    FairyBuildPower,
    FishingBiteChance,
    DropChance,
    StealChance,
    LearnChance,
    EscapeChance,
};

struct AdventureScaleRequest {
    AdventureKind kind = AdventureKind::CasinoPayout;
    core::i64 value = 0;
    core::i32 factor = 1;
    core::i64 ceiling = kSafeRewardCeiling;
};

[[nodiscard]] core::i64 ScaleAdventureRate(const AdventureScaleRequest& req) noexcept;

[[nodiscard]] core::u32 EvalPostTableExp(int row_index, int vanilla_rows, core::u64 base, core::u64 step,
                                         core::u64 ceiling, ScaleCurve curve,
                                         const ScalingConfig* config = nullptr) noexcept;

// Composable probability and bad-luck protection (PRD / BLP) primitives.
[[nodiscard]] core::i32 EvalPityThreshold(core::i32 base_chance, core::i32 ceiling, core::i32 misses, core::i32 step,
                                          core::i32 max_misses) noexcept;
[[nodiscard]] core::i64 EvalLearnDenomSchedule(core::i64 denom, int attempts, int guarantee_attempts, core::i64 start,
                                               int max_shift) noexcept;
[[nodiscard]] core::i64 EvalLearnDenomSmooth(core::i64 denom, int attempts) noexcept;
[[nodiscard]] core::i64 EvalLearnDenomPity(core::i64 denom, int attempts) noexcept;
[[nodiscard]] core::i64 EvalLearnDenomFast(core::i64 denom, int attempts) noexcept;

// Exact x2 fixed-point octave-bracket harmonic Bresenham cadence across g_RouteSpeedScale[1..5].
[[nodiscard]] int SelectHarmonicSpeedIndex(int base_idx, int speed_pct, int& accum, int min_idx = 1,
                                           int max_idx = 5) noexcept;

[[nodiscard]] core::i64 ComposeScaleMultipliers(core::i64 base, core::i64 mult_pct_a, core::i64 mult_pct_b,
                                                core::i64 cap = kDamageCapUncapped) noexcept;

[[nodiscard]] constexpr core::i64 EvalClassicDamageVariance(core::i64 damage, core::u32 roll_index) noexcept {
    const core::i64 factor = kClassicDamageVariance[static_cast<core::usize>(roll_index) & kClassicDamageVarianceMask];
    return (damage * factor) / kPercent;
}

[[nodiscard]] core::i64 EvalClassicPhysicalDamage(core::i64 attacker_pwr, core::i64 defender_def,
                                                  core::u32 roll_index = kClassicNeutralVarianceIndex,
                                                  int element_mod_pct = kPercent, bool low_bit_bonus = false) noexcept;

[[nodiscard]] core::i64 EvalClassicMagicDamage(core::i64 base_value, core::i64 attacker_int, core::i64 defender_int,
                                               core::u32 roll_index = kClassicNeutralVarianceIndex,
                                               int element_mod_pct = kPercent) noexcept;

[[nodiscard]] core::i32 EvalFormationBonusDelta(int formation, int slot, FormationBonusKind kind,
                                                core::i32 syn) noexcept;

[[nodiscard]] core::i64 EvalFormationCurveBonusPct(int formation, int slot, bool is_party, FormationBonusKind kind,
                                                   ScaleCurve curve, const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 ScaleElementResistanceRate(core::i64 rate, core::u16 element_mask, bool is_party_target,
                                                   bool is_boss_target, ScaleCurve curve,
                                                   const ScalingConfig* config = nullptr) noexcept;

[[nodiscard]] core::i64 EvalElementalPropertyScalePct(core::i64 element_dmg_mod, bool is_party_attacker,
                                                      bool is_undead_target, bool is_dragon_action, ScaleCurve curve,
                                                      const ScalingConfig* config = nullptr) noexcept;

} // namespace sim::scaling
