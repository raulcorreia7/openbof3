#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace sim::scaling {
// Core units and fixed-point scales.
inline constexpr int kPercent = 100;
inline constexpr int kPartyEdgeMaxPct = 10;
inline constexpr core::u64 kFixedPointScale = 10000U;
inline constexpr double kEnemyLevelAnchor = 2.0;
inline constexpr double kMaxSettingFactorForHyperbolic = 1.5;

// Core ABI and neutral sentinel constants shared by the scaling subsystem.
inline constexpr int kBattleStatCap = 32767;     // Battle_ScaleStat / s16
inline constexpr int kDamageCapUncapped = 32767; // BattleTurn.hp_change / s16
inline constexpr int kBossScalingNative = 0;
inline constexpr int kBossScalingMatched = 1;
inline constexpr int kBossScalingTiered = 2;
inline constexpr int kMaxBossScalingMode = 2;
inline constexpr int kEnemyPackOff = 0;
inline constexpr int kEnemyPackAdaptive = 4;
inline constexpr int kMaxEnemyPackScaling = 4;
inline constexpr int kMaxLevelClassic = 99;
inline constexpr core::i64 kMaxLevelUnlocked = std::numeric_limits<core::i64>::max();
inline constexpr int kWorldTierNeutral = 0;
inline constexpr int kEnemyLevelCap = 255;
inline constexpr int kMaxScaleCurve = 4;

// Encounter tiers and enemy families.
enum class EnemyEncounterTier : core::u8 {
    Normal = 0,
    ScriptedEvent = 1,
    MiniBoss = 2,
    MajorBoss = 3,
    SuperBoss = 4,
};

[[nodiscard]] constexpr bool IsBossEncounterTier(EnemyEncounterTier tier) noexcept {
    return tier == EnemyEncounterTier::MiniBoss || tier == EnemyEncounterTier::MajorBoss ||
           tier == EnemyEncounterTier::SuperBoss;
}

enum class EnemyFamily : core::u8 {
    None = 0,
    Dragon = 1,
    Demon = 4,
};

// True ABI, integer-width, and engine-safety ceilings.
inline constexpr core::i64 kSafeRewardCeiling = 2'000'000'000; // s32 compare in Char_ApplyLevelUps
inline constexpr int kEnemyHpCap = 32767;                      // s16 cap (65535 is infinite HP sentinel)
inline constexpr int kEnemyApCap = 32767;                      // s16 cap (65535 is infinite AP sentinel)
inline constexpr int kEnemyExpCap = 65535;                     // EnemyBattler.exp is u16
inline constexpr int kEnemyCurrencyCap = 65535;                // EnemyBattler.currency is u16

inline constexpr int kAreaScalingOff = 0;

inline constexpr int kDirectorOff = 0;
inline constexpr int kDirectorGentle = 1;
inline constexpr int kDirectorStandard = 2;
inline constexpr int kDirectorAggressive = 3;
inline constexpr int kMaxDirectorMode = 3;

inline constexpr int kApCostPercentMin = 0;
inline constexpr int kApCostPercentMax = 300;

// Diablo-style Dragon Tier bounds (0 Off/Standard .. 20 Dragon Tier XX).
inline constexpr int kWorldTierMin = 0;
inline constexpr int kWorldTierMax = 20;
inline constexpr double kWorldTierPosHpBase = 1.092;
inline constexpr double kWorldTierPosApBase = 1.055;
inline constexpr double kWorldTierPosCoreBase = 1.052;
inline constexpr double kWorldTierPosDefBase = 1.028;
inline constexpr double kWorldTierPosAgiBase = 1.028;
inline constexpr double kWorldTierPosAbilityBase = 1.062;
inline constexpr double kWorldTierPosExpBase = 1.19;
inline constexpr double kWorldTierPosCurrencyBase = 1.17;
inline constexpr int kWorldTierPosRateBonusPerTier = 15;
inline constexpr int kWorldTierPosPackDivisor = 5;
inline constexpr double kWorldTierPartyOffenseBase = 1.050;
inline constexpr double kWorldTierPartyDefenseBase = 1.026;
inline constexpr double kWorldTierPartyHealBase = 1.038;
inline constexpr double kWorldTierPartyGrowthBase = 1.022;
inline constexpr double kWorldTierPartyBuffPctPerTier = 2.0;
inline constexpr double kWorldTierPartyCritPctPerTier = 0.75;
inline constexpr double kWorldTierPartyAgiBase = 1.020;
inline constexpr double kWorldTierPartyApCostBase = 0.985;

inline constexpr double kPostGameLogCoeff = 0.08;
inline constexpr double kPostGameLogKnee = 50.0;

// Effective growth level curve compressing enemy scaling past Lv 40 and Lv 99.
inline constexpr double kGrowthLinearMaxLevel = 40.0;
inline constexpr double kGrowthMidSlope = 0.28;
inline constexpr double kGrowthClassicMaxLevel = 99.0;
inline constexpr double kGrowthPostSlope = 0.14;

inline constexpr double kBossDragonTrialHpBonusPerTier = 0.012;
inline constexpr double kBossDragonTrialOffBonusPerTier = 0.006;
inline constexpr core::i64 kBossRewardBonusPct = 25;
inline constexpr double kEnemyExpExponent = 2.00;
inline constexpr double kEnemyCurrencyExponent = 1.60;

// Hyperbolic player stat bonus caps and half-saturation constants.
inline constexpr double kSkillPwrMaxBonusPct = 42.0;
inline constexpr double kSkillPwrHalfK = 190.0;
inline constexpr double kMagicIntMaxBonusPct = 38.0;
inline constexpr double kMagicIntHalfK = 250.0;
inline constexpr double kHealIntMaxBonusPct = 42.0;
inline constexpr double kHealIntHalfK = 200.0;
inline constexpr double kBreathHpMaxBonusPct = 36.0;
inline constexpr double kBreathHpHalfK = 1000.0;
inline constexpr double kCritAgiMaxBonusPct = 8.0;
inline constexpr double kCritAgiHalfK = 260.0;
inline constexpr double kTurnSpeedMaxBonusPct = 20.0;

inline constexpr core::i32 kSpellCritPhysicalShareDivisor = 6;
inline constexpr core::i64 kSpellCritDamagePercent = 150;

// Shared combat, consumable, breath, and regen reference constants.
inline constexpr core::i64 kMagicIntSoftCap = 200;
inline constexpr core::i64 kHealIntSoftCap = 200;
inline constexpr core::i64 kCritAgiSoftCap = 120;
inline constexpr core::i64 kSkillStatSoftCap = 250;
inline constexpr core::i64 kSkillAgiHalfDivisor = 2;
inline constexpr core::i64 kBreathHpSoftCap = 1200;
inline constexpr core::i64 kConsumableIntScaleFactor = 2; // 0.5x dampened INT bonus vs spells
inline constexpr core::i64 kClassicPoolRefHp = 999;
inline constexpr core::i64 kClassicPoolRefAp = 999;
inline constexpr core::u64 kTurnRegenBaseBp = 200U;
inline constexpr core::u64 kTurnRegenApBaseBp = 225U;
inline constexpr core::i64 kTurnRegenStatSoftCap = 200;
inline constexpr core::u64 kTurnRegenStatDivisor = 2U;
inline constexpr core::i64 kSproutRegenPercent = 110;
inline constexpr core::i64 kSproutDrainPercent = 90;
inline constexpr core::i64 kCoreStatHpDivisor = 4; // Normalizes max_hp to PWR-like scale
inline constexpr core::i64 kOpposedAnchor = 120;
inline constexpr core::i64 kOpposedMinPct = 82;
inline constexpr core::i64 kOpposedMaxPct = 122;
inline constexpr double kOpposedStrengthDivisor = 220.0;
inline constexpr core::i64 kTriageMaxBonusPct = 15;
inline constexpr core::i64 kBreathDefAgiOrLvlWeight = 4;

inline constexpr core::i32 kDefaultSpellCritBonusPct = 1;
inline constexpr core::i32 kDefaultComebackPeakPct = 10;
inline constexpr core::i32 kDefaultPartyEdgePct = 10;
inline constexpr core::i32 kPartyEdgeHardCapPct = 15;
inline constexpr double kDefaultPostTableExp = 1.12;
inline constexpr double kDrainApCapScale = 0.5;
inline constexpr double kDefenseMultDamp = 0.5;
inline constexpr double kDefaultBuffMaxBonusPct = 40.0;
inline constexpr double kDefaultDebuffRatioScale = 0.35;

inline constexpr core::i64 kEnemyPhysicalOpposedMaxPct = 115;
inline constexpr core::i64 kEnemyMagicOpposedMaxPct = 118;
inline constexpr core::i64 kBuffStepCapPct = 50;
inline constexpr core::i64 kDebuffCapNormal = -30;
inline constexpr core::i64 kDebuffCapBoss = -22;
inline constexpr double kBossDebuffBaseFactor = 0.70;

inline constexpr core::usize kEncounterSlotCount = 8U;

inline constexpr int kDirectorCooldownBattles = 2;
inline constexpr int kDirectorStompTurnsMax = 3;
inline constexpr int kDirectorStompHpMinPct = 75;
inline constexpr int kDirectorGruelingTurnsMin = 10;
inline constexpr int kDirectorGruelingHpMaxPct = 25;
inline constexpr int kDirectorGruelingKoMin = 2;
inline constexpr int kDirectorGruelingStreakThreshold = 2;
inline constexpr int kDirectorStompStreakGentle = 4;

// Classic encounter pack spawn chances out of 16 (Area_EncounterRollEnemies).
inline constexpr std::array<core::u8, 8> kClassicEncounterSpawnChances = {
    0x10U, 0x10U, 0x10U, 0x0AU, 0x08U, 0x06U, 0x04U, 0x02U,
};

enum class EnemyStatKind : core::u8 {
    Hp,
    Ap,
    Power,
    Defense,
    Agility,
    Intelligence,
};

enum class AbilityStatAxis : core::u8 {
    None,
    MaxHp,
    MaxAp,
    Power,
    Defense,
    Agility,
    Intelligence,
    Level,
};

struct CombatStatBlock {
    core::i64 max_hp = 0;
    core::i64 max_ap = 0;
    core::i64 power = 0;
    core::i64 defense = 0;
    core::i64 agility = 0;
    core::i64 intelligence = 0;
    core::i64 level = 0;
};

} // namespace sim::scaling
