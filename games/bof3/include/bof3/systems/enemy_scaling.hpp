#pragma once

// Unbounded enemy/boss scaling around 9 typed *Request entrypoints. Zero legacy 8/999 clamps.

#include <bof3/systems/stats.hpp>
#include <bof3/systems/world_tier.hpp>
#include <engine/sim/scaling_math.hpp>

#include <entt/entity/registry.hpp>

namespace bof3::systems {
inline constexpr f64 kEnemyHpExponent = 1.17;
inline constexpr f64 kEnemyApExponent = 0.95;
inline constexpr f64 kEnemyCoreStatExponent = 0.97;
inline constexpr f64 kEnemyAgiExponent = 0.58;
inline constexpr f64 kEnemyAbilityExponent = 0.81;
inline constexpr f64 kEnemyExpExponent = 2.00;
inline constexpr f64 kEnemyZennyExponent = 1.60;
inline constexpr i32 kSpellCritDefaultModernPct = 10;
inline constexpr i32 kSpellCritMaxNonGuaranteedPct = 75;
inline constexpr i32 kSpellCritIntDivisor = 20;
inline constexpr i32 kSpellCritPhysShareDivisor = 4;
inline constexpr i32 kSpellCritModernBonusPct = 3;
inline constexpr i32 kSpellCritLuckyBonusPct = 8;
inline constexpr i64 kSpellCritPartyEdgePct = 10;
inline constexpr i64 kSpellCritDamagePct = 150;
inline constexpr f64 kConsumableIntFactor = 0.50;
inline constexpr f64 kOpposedAnchor = 60.0;
inline constexpr i64 kOpposedMinPct = 65;
inline constexpr i64 kOpposedMaxPct = 150;
inline constexpr i64 kMaxTriageUrgencyPct = 35;
inline constexpr i64 kMaxDifficultyRewardPct = 180;
inline constexpr i64 kDefaultPackDeltaStep = 4;
inline constexpr i64 kLegacyRefVitalScale = 1000;
inline constexpr i64 kDefaultBreathHpSoftCap = kLegacyRefVitalScale - 1;
inline constexpr i64 kDefaultPoolRefMax = kLegacyRefVitalScale - 1;
inline constexpr i64 kDefaultRegenRefHp = 500;
inline constexpr i64 kDefaultHazardRefHp = kLegacyRefVitalScale - 1;
inline constexpr i64 kDefaultApDrainIntDivisor = 2;
inline constexpr i64 kDefaultHpHybridScaleDivisor = 4;
inline constexpr i32 kNeutralRatePct = 100;
inline constexpr i32 kLuckyExtraEdgePct = 5;
inline constexpr i32 kPartyHazardMitigationPct = 10;
inline constexpr i64 kSentinelVitalValue = 65535;
inline constexpr u32 kUnboundedPackSize = 0u;
inline constexpr i64 kUnboundedScaleCeiling = i64{1} << 50;
inline constexpr i64 kMinScaledStatValue = 1;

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
    f64 hp_exponent = kEnemyHpExponent;
    f64 ap_exponent = kEnemyApExponent;
    f64 core_stat_exponent = kEnemyCoreStatExponent;
    f64 agi_exponent = kEnemyAgiExponent;
    f64 ability_exponent = kEnemyAbilityExponent;
    f64 exp_exponent = kEnemyExpExponent;
    f64 zenny_exponent = kEnemyZennyExponent;
    i64 pack_delta_step = kDefaultPackDeltaStep;
    u32 max_pack_size = kUnboundedPackSize;
};
struct ScaledEnemyResult {
    i64 base_level = kDefaultLevel;
    i64 effective_level = kDefaultLevel;
    u32 reinforcement_count = 0u;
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
};
struct RegenScaleRequest {
    i64 value = 0;
    i64 max_hp = 0;
    i64 defense_or_int = 0;
    i64 current_hp = 0;
    i32 field_regen_pct = 0;
    bool favored_party = false;
    bool enabled = true;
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

// Reusable single-responsibility primitives.
[[nodiscard]] constexpr f64 EnemyStatExponent(EnemyStatKind kind, bool is_boss = false) noexcept {
    switch (kind) {
    case EnemyStatKind::Hp:
        return is_boss ? kBossHpExponent : kEnemyHpExponent;
    case EnemyStatKind::Ap:
        return is_boss ? kBossApExponent : kEnemyApExponent;
    case EnemyStatKind::Power:
    case EnemyStatKind::Defense:
    case EnemyStatKind::Intelligence:
        return is_boss ? kBossCoreStatExponent : kEnemyCoreStatExponent;
    case EnemyStatKind::Agility:
        return is_boss ? kBossAgiExponent : kEnemyAgiExponent;
    }
    return is_boss ? kBossCoreStatExponent : kEnemyCoreStatExponent;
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
[[nodiscard]] bool IsAbilityPowerDerived(EnemyAbilityKind kind) noexcept;
[[nodiscard]] f64 EvalCurveFactor(i64 target_level, i64 base_level, sim::ScaleCurve curve) noexcept;
[[nodiscard]] i64 ApplySoftCap(i64 raw, i64 soft_cap, sim::ScaleCurve curve) noexcept;
[[nodiscard]] i64 ApplyPlayerEdgeAndComeback(i64 value, i64 effective_stat, i32 scaling_pct, i64 divisor,
                                             sim::ScaleCurve curve, bool favored_party, bool lucky_bonus,
                                             i64 current_hp, i64 max_hp) noexcept;
[[nodiscard]] i64 EvalCompositeStat(const ResolvedAttributes& stats, StatKind primary, StatKind secondary) noexcept;
[[nodiscard]] i64 ClampScaledResult(f64 value, i64 floor_val = -kUnboundedScaleCeiling,
                                    i64 ceil_val = kUnboundedScaleCeiling) noexcept;
[[nodiscard]] i64 EvalOpposedFactorPct(i64 atk_stat, i64 def_stat, i32 scaling_pct,
                                       sim::ScaleCurve curve = sim::ScaleCurve::Revamped) noexcept;
[[nodiscard]] i64 EvalTriageUrgencyPct(i64 target_hp, i64 target_max_hp) noexcept;
[[nodiscard]] i64 EvalEncounterDifficultyPct(i64 level_delta, u32 extra_pack_count) noexcept;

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
                                            const EnemyScalingConfig& config) noexcept;
[[nodiscard]] i64 ScaleEnemyAbilityValue(i64 value, EnemyAbilityKind kind, i64 base_level, i64 effective_level,
                                         const EnemyScalingConfig& config) noexcept;
[[nodiscard]] ScaledEnemyResult ScaleEnemyAttributes(const BaseAttributes& base, i64 target_level, u32 base_pack_count,
                                                     const EnemyScalingConfig& config) noexcept;
struct SpellCritRequest {
    i32 base_pct = 0;
    i64 caster_int = 0;
    i64 target_int = 0;
    i32 caster_phys_crit = 0;
    bool is_party = false;
    sim::ScaleCurve curve = sim::ScaleCurve::Revamped;
    i32 rng_bonus_pct = 0;
};
[[nodiscard]] i32 EvalSpellCritChancePct(const SpellCritRequest& req) noexcept;
[[nodiscard]] i64 ApplySpellCritDamage(i64 damage, i64 cap = kUnboundedScaleCeiling) noexcept;
void ApplyUnboundedEnemyScaling(entt::registry& reg, entt::entity enemy, i64 target_level,
                                const EnemyScalingConfig& config);
} // namespace bof3::systems
