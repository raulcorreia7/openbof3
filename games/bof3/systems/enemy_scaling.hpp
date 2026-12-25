#pragma once

// Unbounded enemy/boss scaling around 9 typed *Request entrypoints. Zero classic 8/999 clamps.

#include <bof3/systems/enemy_encounter_tier.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/systems/world_tier.hpp>
#include <engine/sim/scaling_math.hpp>

#include <entt/entity/registry.hpp>

namespace bof3::systems {
// Normal-tier DEF < PWR exponents aligned with kEncounterTierExponents[Normal].
inline constexpr f64 kEnemyHpExponent = kEncounterTierExponents[0].hp;
inline constexpr f64 kEnemyApExponent = kEncounterTierExponents[0].ap;
inline constexpr f64 kEnemyCoreStatExponent = kEncounterTierExponents[0].power;
inline constexpr f64 kEnemyDefenseExponent = kEncounterTierExponents[0].defense;
inline constexpr f64 kEnemyAgiExponent = kEncounterTierExponents[0].agility;
inline constexpr f64 kEnemyAbilityExponent = kEncounterTierExponents[0].ability;
inline constexpr f64 kEnemyExpExponent = 2.00;
inline constexpr f64 kEnemyZennyExponent = 1.60;
inline constexpr i32 kSpellCritDefaultModernPct = 10;
inline constexpr i32 kSpellCritMaxNonGuaranteedPct = 75;
inline constexpr i32 kSpellCritIntDivisor = 20;
inline constexpr i32 kSpellCritPhysShareDivisor = 4;
inline constexpr i32 kSpellCritModernBonusPct = 2;
inline constexpr i32 kSpellCritLuckyBonusPct = 4;
inline constexpr i64 kSpellCritPartyEdgePct = 10;
inline constexpr i64 kSpellCritDamagePct = 150;
inline constexpr f64 kConsumableIntFactor = 0.50;
inline constexpr f64 kOpposedAnchor = 120.0;
inline constexpr i64 kOpposedMinPct = 65;
inline constexpr i64 kOpposedMaxPct = 150;
inline constexpr i64 kMaxTriageUrgencyPct = 15;
inline constexpr i64 kMaxDifficultyRewardPct = 124;
inline constexpr i64 kDefaultPackDeltaStep = 4;
inline constexpr i64 kClassicRefVitalScale = 1000;
inline constexpr i64 kDefaultBreathHpSoftCap = 1200;
inline constexpr i64 kDefaultPoolRefMax = kClassicRefVitalScale - 1;
inline constexpr i64 kDefaultRegenRefHp = 500;
inline constexpr i64 kDefaultHazardRefHp = kClassicRefVitalScale - 1;
inline constexpr i64 kDefaultApDrainIntDivisor = 2;
inline constexpr i64 kDefaultHpHybridScaleDivisor = 4;
inline constexpr i32 kNeutralRatePct = 100;
inline constexpr i32 kLuckyExtraEdgePct = 2;
inline constexpr i32 kPartyHazardMitigationPct = 10;
inline constexpr i64 kEnemyHpCap = 32767;
inline constexpr i64 kEnemyApCap = 32767;
inline constexpr i64 kSentinelVitalValue = 65535;
inline constexpr u32 kUnboundedPackSize = 0u;
inline constexpr i64 kUnboundedScaleCeiling = i64{1} << 50;
inline constexpr i64 kMinScaledStatValue = 1;
inline constexpr f64 kPlayerStatHalfK = 220.0;
inline constexpr f64 kOverdriveBoostBonusPct = 20.0;
inline constexpr i32 kOverdriveEdgeBonusPct = 4;
inline constexpr i32 kOverdriveSpellCritBonusPct = 4;
inline constexpr i32 kOverdriveGrowthBonusPct = 6;
inline constexpr i32 kOverdrivePercentHpBonusPct = 6;
inline constexpr f64 kEnemyDefMultDamping = 0.5;
inline constexpr f64 kGrowthEarlyKnee = 40.0;
inline constexpr f64 kGrowthClassicCap = 99.0;
inline constexpr f64 kGrowthEarlyEnd = 42.0;
inline constexpr f64 kGrowthMidSlope = 0.28;
inline constexpr f64 kGrowthMidEnd = 58.52;
inline constexpr f64 kGrowthLateSlope = 0.14;
inline constexpr i64 kEnemyMagicOpposedMaxPct = 112;

// Sensible UI/config preset tuning bounds matching enhanced rules (engine data stays unbounded).
namespace scaling_preset_bounds {
inline constexpr i64 kMinLevelOffset = -50, kMaxLevelOffset = 50, kMinLevelTarget = 0, kMaxLevelTarget = 255;
inline constexpr i32 kMinCombatScalePct = -200, kMaxCombatScalePct = 300;
inline constexpr i32 kMinLevelingSpeedPct = 0, kMaxLevelingSpeedPct = 500, kMaxBenchExpPct = 200;
inline constexpr i32 kMaxEncounterRatePct = 400, kMaxApCostPct = 300;
inline constexpr i32 kMinShopRatePct = 10, kMaxShopRatePct = 300;
inline constexpr i32 kMinFastRunPct = 50, kMaxFastRunPct = 300;
inline constexpr i32 kMaxMultiplier = 10, kMinFairySpeed = 1, kMaxActionRatePct = 500;
} // namespace scaling_preset_bounds

enum class EnemyStatKind : u8 { Hp = 0, Ap, Power, Defense, Agility, Intelligence };
enum class EnemyAbilityKind : u8 {
    Physical = 0,
    HybridPhysical,
    Magic,
    Dragon,
    Breath,
    DrainHp,
    DrainAp,
    FixedPower,
    Heal,
    Revive,
    PercentHp,
    InstantDeath,
    Cleanse,
    Utility,
    StatChange,
};
enum class ItemEffectKind : u8 { HpHeal = 0, ApRestore, Offensive };
enum class ItemUseSource : u8 { Consumable = 0, WeaponEffect = 1, ArmorEffect = 2, AccessoryEffect = 3 };
enum class RewardKind : u8 { Exp = 0, Zenny, PackCount, Reinforcements };
enum class EconomyKind : u8 { ShopBuy = 0, ShopSell, InnCost, ApCost };
enum class AdventureRateKind : u8 { CasinoPayout = 0, FairyBuildPower, FishingBite, DropRate, StealRate, EscapeRate };
struct CombatantSnapshot {
    i64 level = 0;
    i64 hp = 0;
    i64 max_hp = 0;
    i64 ap = 0;
    i64 max_ap = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    bool is_party = false;
    bool valid = false;
};
struct EnemyScalingConfig {
    bool enabled = false;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    ScalingFormula formula = ScalingFormula::Balanced;
    BossScalingMode boss_scaling_mode = BossScalingMode::Native;
    EnemyPackScaling enemy_pack_scaling = EnemyPackScaling::Off;
    bool overdrive_boost = false;
    f64 hp_exponent = kEnemyHpExponent;
    f64 ap_exponent = kEnemyApExponent;
    f64 core_stat_exponent = kEnemyCoreStatExponent;
    f64 agi_exponent = kEnemyAgiExponent;
    f64 ability_exponent = kEnemyAbilityExponent;
    f64 exp_exponent = kEnemyExpExponent;
    f64 zenny_exponent = kEnemyZennyExponent;
    i64 pack_delta_step = kDefaultPackDeltaStep;
    u32 max_pack_size = kUnboundedPackSize;
    i32 dragon_trial = kDragonTrialNeutral;
};
struct ScaledEnemyResult {
    i64 base_level = kDefaultLevel;
    i64 effective_level = kDefaultLevel;
    u32 reinforcement_count = 0u;
    EnemyEncounterTier resolved_tier = EnemyEncounterTier::Normal;
    BaseAttributes scaled_stats{};
};
struct EnemyStatScaleRequest {
    i64 value = 0;
    EnemyStatKind kind = EnemyStatKind::Hp;
    i64 base_level = kDefaultLevel;
    i64 effective_level = kDefaultLevel;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i32 dragon_trial = kDragonTrialNeutral;
    bool is_boss = false;
    bool enabled = true;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    BossScalingMode boss_scaling_mode = BossScalingMode::TieredBosses;
    Opt<ScalingFormula> formula = std::nullopt;
    bool overdrive_boost = false;
    i32 party_avg_level = 0;
    i32 max_level = kTrialClassicCapLevel;
};
struct AbilityScaleRequest {
    i64 value = 0;
    EnemyAbilityKind kind = EnemyAbilityKind::Magic;
    i64 base_level = kDefaultLevel;
    i64 effective_level = kDefaultLevel;
    ResolvedAttributes user_stats{};
    CombatantSnapshot target{};
    StatKind primary_stat = StatKind::Intelligence;
    StatKind secondary_stat = StatKind::Intelligence;
    i32 skill_pwr_scaling_pct = 0;
    i32 magic_int_scaling_pct = 0;
    i64 current_hp = 0;
    bool favored_party = false;
    bool lucky_bonus = false;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i32 dragon_trial = kDragonTrialNeutral;
    bool is_boss = false;
    bool enabled = true;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    BossScalingMode boss_scaling_mode = BossScalingMode::TieredBosses;
    Opt<ScalingFormula> formula = std::nullopt;
    bool overdrive_boost = false;
    i32 party_avg_level = 0;
    i32 max_level = kTrialClassicCapLevel;
};
struct HealScaleRequest {
    i64 value = 0;
    i64 base_level = kDefaultLevel;
    i64 effective_level = kDefaultLevel;
    i64 user_int = 0;
    i64 current_hp = 0;
    i64 max_hp = 0;
    CombatantSnapshot target{};
    i32 healing_int_scaling_pct = 0;
    bool favored_party = false;
    bool lucky_bonus = false;
    bool already_scaled_in_heal_hook = false;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i32 dragon_trial = kDragonTrialNeutral;
    bool is_boss = false;
    bool enabled = true;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    BossScalingMode boss_scaling_mode = BossScalingMode::TieredBosses;
    Opt<ScalingFormula> formula = std::nullopt;
    bool overdrive_boost = false;
    i32 party_avg_level = 0;
    i32 max_level = kTrialClassicCapLevel;
};
struct ItemScaleRequest {
    i64 amount = 0;
    ItemEffectKind kind = ItemEffectKind::HpHeal;
    i64 user_int = 0;
    i64 target_max_pool = 0;
    i64 retail_ref_max = kDefaultPoolRefMax;
    CombatantSnapshot target{};
    i64 base_level = kDefaultLevel;
    i64 effective_level = kDefaultLevel;
    i32 scaling_pct = 0;
    bool favored_party = false;
    bool lucky_bonus = false;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    bool enabled = true;
    ItemUseSource source = ItemUseSource::Consumable;
    i64 user_pwr = 0;
    Opt<ScalingFormula> formula = std::nullopt;
    bool overdrive_boost = false;
    i32 dragon_trial = kDragonTrialNeutral;
};
struct RegenScaleRequest {
    i64 value = 0;
    i64 max_hp = 0;
    i64 defense_or_int = 0;
    i64 current_hp = 0;
    i32 field_regen_pct = 0;
    bool favored_party = false;
    bool enabled = true;
    Opt<ScalingFormula> formula = std::nullopt;
    i32 dragon_trial = kDragonTrialNeutral;
};
struct HazardScaleRequest {
    i64 value = 0;
    i64 max_hp = 0;
    bool enemy_scaling_active = false;
    bool favored_party = false;
};
struct RewardScaleRequest {
    i64 value = 0;
    RewardKind kind = RewardKind::Exp;
    i64 base_level = kDefaultLevel;
    i64 effective_level = kDefaultLevel;
    i64 pack_delta_step = kDefaultPackDeltaStep;
    u32 max_pack_size = kUnboundedPackSize;
    u32 extra_pack_count = 0u;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i32 dragon_trial = kDragonTrialNeutral;
    bool is_boss = false;
    bool enabled = true;
    EnemyEncounterTier tier = EnemyEncounterTier::Normal;
    EnemyPackScaling enemy_pack_scaling = EnemyPackScaling::Off;
    i32 encounter_id = encounter_ids::kRandom;
    Opt<ScalingFormula> formula = std::nullopt;
    BossScalingMode boss_scaling_mode = BossScalingMode::Native;
    i32 party_avg_level = 0;
    i32 max_level = kTrialClassicCapLevel;
};
struct EconomyScaleRequest {
    i64 value = 0;
    EconomyKind kind = EconomyKind::ShopBuy;
    i32 rate_pct = kNeutralRatePct;
};
struct AdventureScaleRequest {
    i64 value = 0;
    AdventureRateKind kind = AdventureRateKind::CasinoPayout;
    i32 rate_pct = kNeutralRatePct;
    i64 attacker_agi = 0;
    i64 defender_agi = 0;
    i64 level_delta = 0;
    u32 extra_pack_count = 0u;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i32 dragon_trial = kDragonTrialNeutral;
};

[[nodiscard]] constexpr f64 EnemyTierStatExponent(EnemyStatKind kind, EnemyEncounterTier tier) noexcept {
    const TierExponentSpec& spec = ExponentsForTier(tier);
    switch (kind) {
    case EnemyStatKind::Hp:
        return spec.hp;
    case EnemyStatKind::Ap:
        return spec.ap;
    case EnemyStatKind::Power:
        return spec.power;
    case EnemyStatKind::Defense:
        return spec.defense;
    case EnemyStatKind::Agility:
        return spec.agility;
    case EnemyStatKind::Intelligence:
        return spec.intelligence;
    }
    return spec.power;
}
[[nodiscard]] constexpr f64 EnemyStatExponent(EnemyStatKind kind, bool is_boss = false) noexcept {
    return EnemyTierStatExponent(kind, is_boss ? EnemyEncounterTier::MajorBoss : EnemyEncounterTier::Normal);
}
[[nodiscard]] constexpr i64 ClampNonLethalHp(i64 hp) noexcept {
    return hp < 1 ? 1 : hp;
}
[[nodiscard]] constexpr i64 ClampNonLethalAp(i64 ap) noexcept {
    return ap < 0 ? 0 : ap;
}
[[nodiscard]] constexpr bool IsSentinelVital(i64 value) noexcept {
    return value == kSentinelVitalValue;
}
[[nodiscard]] constexpr i32 ResolvePartyAvgLevelForWorldTier(i64 effective_level, i32 party_avg_level) noexcept {
    if (party_avg_level > 0) return party_avg_level;
    return static_cast<i32>(effective_level > 0 ? effective_level : 1);
}
[[nodiscard]] bool IsAbilityPowerDerived(EnemyAbilityKind kind) noexcept;
[[nodiscard]] i64 ScalePlayerLevelUpGain(i64 gain, ScalingFormula formula, bool overdrive_boost = false,
                                         i32 dragon_trial = kDragonTrialNeutral) noexcept;
[[nodiscard]] f64 EvalEffectiveGrowthLevel(f64 lvl) noexcept;
[[nodiscard]] f64 EvalAnchoredLevelRatio(i64 target_level, i64 base_level, ScalingFormula formula) noexcept;
[[nodiscard]] f64 EvalCurveFactor(i64 target_level, i64 base_level, sim::ScaleCurve curve) noexcept;
[[nodiscard]] i64 EvalBoundedPlayerBonusPct(i64 effective_stat, i32 scaling_pct, i32 max_cap_pct,
                                            bool overdrive_boost = false) noexcept;
[[nodiscard]] i64 ApplySoftCap(i64 raw, i64 soft_cap, sim::ScaleCurve curve) noexcept;
[[nodiscard]] i64 ApplyPlayerEdgeAndComeback(i64 value, i64 effective_stat, i32 scaling_pct, i64 divisor,
                                             sim::ScaleCurve curve, bool favored_party, bool lucky_bonus,
                                             i64 current_hp, i64 max_hp, Opt<ScalingFormula> formula = std::nullopt,
                                             bool overdrive_boost = false) noexcept;
[[nodiscard]] i64 EvalCompositeStat(const ResolvedAttributes& stats, StatKind primary, StatKind secondary) noexcept;
[[nodiscard]] i64 ClampScaledResult(f64 value, i64 floor_val = -kUnboundedScaleCeiling,
                                    i64 ceil_val = kUnboundedScaleCeiling) noexcept;
[[nodiscard]] i64 EvalOpposedFactorPct(i64 atk_stat, i64 def_stat, i32 scaling_pct,
                                       sim::ScaleCurve curve = sim::ScaleCurve::Revamped,
                                       Opt<ScalingFormula> formula = std::nullopt) noexcept;
[[nodiscard]] i64 EvalTriageUrgencyPct(i64 target_hp, i64 target_max_hp) noexcept;
[[nodiscard]] i64 EvalEncounterDifficultyPct(i64 level_delta, u32 extra_pack_count) noexcept;
[[nodiscard]] u32 ComputeEnemyPackDelta(EnemyPackScaling mode, i32 encounter_id, EnemyEncounterTier tier,
                                        i64 base_level, i64 effective_level, i64 pack_delta_step,
                                        i32 dragon_trial = kDragonTrialNeutral) noexcept;

// 9 main reusable typed per-domain scaling entrypoints.
[[nodiscard]] i64 ScaleEnemyStat(const EnemyStatScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleAbilityDamage(const AbilityScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleHealAmount(const HealScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleItemEffect(const ItemScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleRegenStep(const RegenScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleHazardDamage(const HazardScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleReward(const RewardScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleEconomyPrice(const EconomyScaleRequest& req) noexcept;
[[nodiscard]] i64 ScaleAdventureRate(const AdventureScaleRequest& req) noexcept;

// Convenience batch/ECS helpers composed directly from the 9 entrypoints.
[[nodiscard]] u32 ComputeUnboundedPackCount(u32 base_pack_count, i64 base_level, i64 effective_level,
                                            const EnemyScalingConfig& config, i32 encounter_id = encounter_ids::kRandom,
                                            EnemyEncounterTier tier = EnemyEncounterTier::Normal) noexcept;
[[nodiscard]] i64 ScaleEnemyAbilityValue(i64 value, EnemyAbilityKind kind, i64 base_level, i64 effective_level,
                                         const EnemyScalingConfig& config,
                                         EnemyEncounterTier tier = EnemyEncounterTier::Normal) noexcept;
[[nodiscard]] ScaledEnemyResult ScaleEnemyAttributes(const BaseAttributes& base, i64 target_level, u32 base_pack_count,
                                                     const EnemyScalingConfig& config,
                                                     EnemyEncounterTier tier = EnemyEncounterTier::Normal,
                                                     i32 encounter_id = encounter_ids::kRandom) noexcept;
struct SpellCritRequest {
    i32 base_pct = 0;
    i64 caster_int = 0;
    i64 target_int = 0;
    i32 caster_phys_crit = 0;
    bool is_party = false;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i32 rng_bonus_pct = 0;
    Opt<ScalingFormula> formula = std::nullopt;
    bool overdrive_boost = false;
};
[[nodiscard]] i32 EvalSpellCritChancePct(const SpellCritRequest& req) noexcept;
[[nodiscard]] i64 ApplySpellCritDamage(i64 damage, i64 cap = kUnboundedScaleCeiling) noexcept;
void ApplyUnboundedEnemyScaling(entt::registry& reg, entt::entity enemy, i64 target_level,
                                const EnemyScalingConfig& config, EnemyEncounterTier tier = EnemyEncounterTier::Normal);
} // namespace bof3::systems
