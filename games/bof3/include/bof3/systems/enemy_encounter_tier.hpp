#pragma once

// Enemy encounter tiers (all 56 retail encounter IDs + notable enemy IDs),
// DEF < PWR tiered exponents, 5 selectable scaling formulas, and toggleable
// overdrive/pack/boss-scaling controls.

#include <engine/base/scalars.hpp>
#include <engine/sim/scaling_math.hpp>

#include <array>

namespace bof3::systems {

using core::f64;
using core::i32;
using core::i64;
using core::u8;

inline constexpr f64 kEnemyLevelAnchor = 2.0;
inline constexpr i32 kRetailEncounterCount = 56;
inline constexpr i32 kMaxScalingFormulaIndex = 4;

enum class EnemyEncounterTier : u8 {
    Normal = 0,
    ScriptedEvent,
    MiniBoss,
    MajorBoss,
    SuperBoss,
};

enum class ScalingFormula : u8 {
    Classic = 0,
    Balanced = 1,
    Dynamic = 2,
    Tactical = 3,
    Overdrive = 4,
};

enum class BossScalingMode : u8 {
    Native = 0,
    LevelMatched = 1,
    TieredBosses = 2,
};

enum class EnemyPackScaling : u8 {
    Off = 0,
    Subtle = 1,
    Balanced = 2,
    Swarm = 3,
    Adaptive = 4,
};

inline constexpr i32 kEnemyPackAdaptive = 4;
inline constexpr i32 kMaxEnemyPackScaling = 4;

struct TierExponentSpec {
    f64 hp = 1.0;
    f64 ap = 1.0;
    f64 power = 1.0;
    f64 defense = 1.0;
    f64 agility = 1.0;
    f64 intelligence = 1.0;
    f64 ability = 1.0;
};

inline constexpr i32 kDefaultSkillCapPct = 40;
inline constexpr i32 kDefaultMagicCapPct = 45;
inline constexpr i32 kDefaultHealCapPct = 42;
inline constexpr i32 kDefaultCritBonusPct = 10;
inline constexpr i32 kDefaultSpellCritBonusPct = 3;
inline constexpr i32 kDefaultComebackMaxPct = 12;
inline constexpr i32 kDefaultPartyEdgePct = 10;
inline constexpr i64 kDefaultOpposedMinPct = 75;
inline constexpr i64 kDefaultOpposedMaxPct = 130;
inline constexpr f64 kDefaultOpposedExponent = 0.30;
inline constexpr i32 kDefaultPlayerGrowthPct = 100;
inline constexpr f64 kDefaultBuffMaxBonusPct = 40.0;
inline constexpr f64 kDefaultDebuffRatioScale = 0.35;
inline constexpr i32 kPackSubtleMaxExtra = 1;
inline constexpr i32 kPackBalancedMaxExtra = 2;
inline constexpr i32 kPackSwarmMaxExtra = 3;
inline constexpr i32 kPackAdaptiveMaxExtra = 4;

struct ScalingFormulaProfile {
    ScalingFormula formula = ScalingFormula::Balanced;
    f64 mid_curve_boost = 0.0;
    f64 late_soft_exp = 1.0;
    f64 boss_pressure_mul = 1.0;
    i32 skill_cap_pct = kDefaultSkillCapPct;
    i32 magic_cap_pct = kDefaultMagicCapPct;
    i32 heal_cap_pct = kDefaultHealCapPct;
    i32 crit_bonus_pct = kDefaultCritBonusPct;
    i32 spell_crit_bonus_pct = kDefaultSpellCritBonusPct;
    i32 comeback_max_pct = kDefaultComebackMaxPct;
    i32 party_edge_pct = kDefaultPartyEdgePct;
    i64 opposed_min_pct = kDefaultOpposedMinPct;
    i64 opposed_max_pct = kDefaultOpposedMaxPct;
    f64 opposed_exponent = kDefaultOpposedExponent;
    i32 player_growth_pct = kDefaultPlayerGrowthPct;
    f64 enemy_stat_mult = 1.0;
    f64 enemy_reward_mult = 1.0;
    f64 item_effect_mult = 1.0;
    f64 weapon_effect_mult = 1.0;
    f64 buff_max_bonus_pct = kDefaultBuffMaxBonusPct;
    f64 debuff_ratio_scale = kDefaultDebuffRatioScale;
    i32 hit_evade_bias_pct = 0;
    i32 status_hit_bias_pct = 0;
    f64 stat_leverage_mult = 1.0;
    f64 regen_mult = 1.0;
    i32 percent_hp_bonus_pct = 0;
};

enum class EnemyFamily : u8 {
    None = 0,
    Dragon = 1,
    Demon = 4,
};

// Notable retail enemy IDs driving tier overrides regardless of encounter slot.
namespace enemy_ids {
inline constexpr u8 kGooNormal = 0x18u;
inline constexpr u8 kGooKing = 0x2Eu;
inline constexpr u8 kGooTitan = 0x31u;
inline constexpr u8 kBossGoblin = 0x32u;
inline constexpr u8 kNina = 0x40u;
inline constexpr u8 kDodaiA = 0x4Eu;
inline constexpr u8 kDodaiB = 0x4Fu;
inline constexpr u8 kBeydA = 0x58u;
inline constexpr u8 kBeydB = 0x59u;
inline constexpr u8 kArchMage = 0x7Cu;
inline constexpr u8 kSampleFirst = 0x97u;
inline constexpr u8 kSampleLast = 0xA2u;
inline constexpr u8 kDragonLord = 0xA9u;
inline constexpr u8 kDrak = 0xB3u;
inline constexpr u8 kBerserker = 0xB4u;
inline constexpr u8 kMyria = 0xB5u;
} // namespace enemy_ids

// Retail BattleEncounterId values (0..55).
namespace encounter_ids {
inline constexpr i32 kRandom = 0;
inline constexpr i32 kGaryMogu = 1;
inline constexpr i32 kNueMountGlaus = 2;
inline constexpr i32 kNueCave = 3;
inline constexpr i32 kMinerEngineer = 4;
inline constexpr i32 kEngineerForeman = 5;
inline constexpr i32 kMinerForeman = 6;
inline constexpr i32 kWorkerOperator = 7;
inline constexpr i32 kTorast = 8;
inline constexpr i32 kKassen = 9;
inline constexpr i32 kGaltel = 10;
inline constexpr i32 kDoksen = 11;
inline constexpr i32 kAmalgam = 12;
inline constexpr i32 kBalioSunderCapture = 13;
inline constexpr i32 kRocky = 14;
inline constexpr i32 kPooch = 15;
inline constexpr i32 kBalioSunderRescue = 16;
inline constexpr i32 kMutant = 17;
inline constexpr i32 kContestClaw = 18;
inline constexpr i32 kContestCawer = 19;
inline constexpr i32 kContestPatrio = 20;
inline constexpr i32 kContestEmitai = 21;
inline constexpr i32 kContestGarr = 22;
inline constexpr i32 kBully = 23;
inline constexpr i32 kStallion = 24;
inline constexpr i32 kBeydTraining1 = 25;
inline constexpr i32 kBeydTraining2 = 26;
inline constexpr i32 kBeydZigDuel = 27;
inline constexpr i32 kGazer = 28;
inline constexpr i32 kDolphin = 29;
inline constexpr i32 kGisshan = 30;
inline constexpr i32 kGarrAngelTower = 31;
inline constexpr i32 kDragonZombie = 32;
inline constexpr i32 kWeretiger = 33;
inline constexpr i32 kMikba = 34;
inline constexpr i32 kGaist = 35;
inline constexpr i32 kAngler = 36;
inline constexpr i32 kElder = 37;
inline constexpr i32 kAmmonite = 38;
inline constexpr i32 kSample1 = 39;
inline constexpr i32 kSample10 = 48;
inline constexpr i32 kManmo = 49;
inline constexpr i32 kChimera = 50;
inline constexpr i32 kArwan = 51;
inline constexpr i32 kDragonLord = 52;
inline constexpr i32 kHugeSlug = 53;
inline constexpr i32 kShroom = 54;
inline constexpr i32 kMyria = 55;
} // namespace encounter_ids

// DEF < PWR tiered exponents matching the rebalanced multi-tier scaling model.
inline constexpr std::array<TierExponentSpec, 5> kEncounterTierExponents{{
    {.hp = 1.08, .ap = 0.80, .power = 0.86, .defense = 0.74, .agility = 0.50, .intelligence = 0.80, .ability = 0.40},
    {.hp = 0.00, .ap = 0.00, .power = 0.00, .defense = 0.00, .agility = 0.00, .intelligence = 0.00, .ability = 0.00},
    {.hp = 1.12, .ap = 0.84, .power = 0.88, .defense = 0.76, .agility = 0.52, .intelligence = 0.83, .ability = 0.44},
    {.hp = 1.16, .ap = 0.86, .power = 0.90, .defense = 0.78, .agility = 0.54, .intelligence = 0.85, .ability = 0.47},
    {.hp = 1.20, .ap = 0.88, .power = 0.92, .defense = 0.80, .agility = 0.56, .intelligence = 0.87, .ability = 0.50},
}};

inline constexpr std::array<ScalingFormulaProfile, 5> kScalingFormulaProfiles{{
    // Classic: gentle retail-faithful anchored power-law.
    {ScalingFormula::Classic,
     0.00,
     1.00,
     1.00,
     28,
     32,
     30,
     12,
     0,
     0,
     4,
     85,
     118,
     0.25,
     100,
     1.00,
     1.00,
     1.00,
     1.00,
     20.0,
     0.20,
     0,
     0,
     0.90,
     1.00,
     0},
    // Balanced (default Modern): flat synchronized hits-to-kill across Lv 5..255.
    {ScalingFormula::Balanced,
     0.08,
     0.96,
     1.00,
     32,
     36,
     38,
     16,
     3,
     10,
     10,
     82,
     122,
     0.28,
     104,
     1.00,
     1.00,
     1.04,
     1.06,
     40.0,
     0.35,
     0,
     0,
     1.00,
     1.06,
     6},
    // Dynamic: mild mid-game progression curve with crisp opposed payoff.
    {ScalingFormula::Dynamic,
     0.12,
     0.90,
     1.00,
     38,
     44,
     44,
     18,
     4,
     12,
     7,
     80,
     125,
     0.34,
     106,
     1.00,
     1.04,
     1.08,
     1.10,
     45.0,
     0.40,
     2,
     3,
     1.08,
     1.08,
     8},
    // Tactical: tighter base edge, payoff on weakness, formation, and debuff mastery.
    {ScalingFormula::Tactical,
     0.14,
     0.95,
     1.04,
     36,
     42,
     42,
     14,
     2,
     8,
     6,
     78,
     128,
     0.36,
     102,
     1.03,
     1.08,
     1.10,
     1.14,
     50.0,
     0.48,
     -2,
     4,
     1.25,
     1.02,
     7},
    // Overdrive: heroic power curve with elevated hyperbolic caps and boss counter-pressure.
    {ScalingFormula::Overdrive,
     0.16,
     0.88,
     1.06,
     65,
     75,
     70,
     22,
     8,
     18,
     10,
     84,
     126,
     0.35,
     112,
     1.05,
     1.12,
     1.20,
     1.25,
     55.0,
     0.45,
     4,
     6,
     1.12,
     1.18,
     12},
}};

[[nodiscard]] constexpr bool IsBossEncounterTier(EnemyEncounterTier tier) noexcept {
    return tier == EnemyEncounterTier::MiniBoss || tier == EnemyEncounterTier::MajorBoss ||
           tier == EnemyEncounterTier::SuperBoss;
}

[[nodiscard]] constexpr bool HeroicBoostActive(ScalingFormula formula, bool overdrive_boost) noexcept {
    return overdrive_boost && formula != ScalingFormula::Overdrive;
}

namespace detail {

inline constexpr u8 kNoTierOverride = 0xFFu;
inline constexpr core::usize kEnemyTypeTableSize = 256u;

[[nodiscard]] constexpr std::array<u8, kEnemyTypeTableSize> MakeEnemyTypeOverrideTable() noexcept {
    std::array<u8, kEnemyTypeTableSize> t{};
    for (auto& slot : t) slot = kNoTierOverride;
    const auto set_all = [&](auto ids, EnemyEncounterTier tier) constexpr {
        for (const u8 id : ids) t[id] = static_cast<u8>(tier);
    };
    constexpr std::array<u8, 8> kScripted{0x0Du,
                                          0x1Du,
                                          0x1Eu,
                                          enemy_ids::kNina,
                                          enemy_ids::kDodaiA,
                                          enemy_ids::kDodaiB,
                                          enemy_ids::kBeydA,
                                          enemy_ids::kBeydB};
    constexpr auto kSuper = std::to_array<u8>({enemy_ids::kGooKing, enemy_ids::kArchMage, enemy_ids::kDragonLord,
                                               enemy_ids::kDrak, enemy_ids::kBerserker, enemy_ids::kMyria});
    constexpr std::array<u8, 24> kMajor{0x0Eu, 0x29u, 0x2Au, 0x2Bu, 0x41u, 0x47u, 0x4Bu, 0x54u,
                                        0x5Bu, 0x61u, 0x64u, 0x65u, 0x66u, 0x69u, 0x6Au, 0x6Eu,
                                        0x75u, 0x77u, 0x94u, 0x95u, 0x96u, 0xA6u, 0xA7u, 0xA8u};
    constexpr std::array<u8, 34> kMini{0x1Cu,
                                       0x25u,
                                       0x26u,
                                       0x27u,
                                       0x28u,
                                       enemy_ids::kGooTitan,
                                       enemy_ids::kBossGoblin,
                                       0x3Du,
                                       0x3Eu,
                                       0x48u,
                                       0x49u,
                                       0x4Au,
                                       0x4Cu,
                                       0x4Du,
                                       0x55u,
                                       0x56u,
                                       0x57u,
                                       0x5Au,
                                       0x62u,
                                       0x63u,
                                       0x67u,
                                       0x7Bu,
                                       0x7Du,
                                       0x7Eu,
                                       0x83u,
                                       0x85u,
                                       0x88u,
                                       0x89u,
                                       0x8Bu,
                                       0x91u,
                                       0x92u,
                                       0x93u,
                                       0xB0u,
                                       0xB1u};
    set_all(kScripted, EnemyEncounterTier::ScriptedEvent);
    set_all(kSuper, EnemyEncounterTier::SuperBoss);
    set_all(kMajor, EnemyEncounterTier::MajorBoss);
    set_all(kMini, EnemyEncounterTier::MiniBoss);
    for (u8 id = enemy_ids::kSampleFirst; id <= enemy_ids::kSampleLast; ++id) {
        t[id] = static_cast<u8>(EnemyEncounterTier::MiniBoss);
    }
    return t;
}

inline constexpr std::array<u8, kEnemyTypeTableSize> kEnemyTypeOverrideTable = MakeEnemyTypeOverrideTable();

} // namespace detail

[[nodiscard]] constexpr EnemyEncounterTier ClassifyEnemyTypeOverride(u8 enemy_type, bool& matched) noexcept {
    const u8 entry = detail::kEnemyTypeOverrideTable[enemy_type];
    if (entry == detail::kNoTierOverride) {
        matched = false;
        return EnemyEncounterTier::Normal;
    }
    matched = true;
    return static_cast<EnemyEncounterTier>(entry);
}

[[nodiscard]] constexpr bool IsScriptedEventEnemy(u8 enemy_type) noexcept {
    bool matched = false;
    return ClassifyEnemyTypeOverride(enemy_type, matched) == EnemyEncounterTier::ScriptedEvent && matched;
}

[[nodiscard]] constexpr bool IsSuperBossEnemy(u8 enemy_type) noexcept {
    bool matched = false;
    return ClassifyEnemyTypeOverride(enemy_type, matched) == EnemyEncounterTier::SuperBoss && matched;
}

[[nodiscard]] constexpr bool IsMiniBossEnemy(u8 enemy_type) noexcept {
    bool matched = false;
    return ClassifyEnemyTypeOverride(enemy_type, matched) == EnemyEncounterTier::MiniBoss && matched;
}

[[nodiscard]] constexpr bool IsMajorBossEnemy(u8 enemy_type) noexcept {
    bool matched = false;
    return ClassifyEnemyTypeOverride(enemy_type, matched) == EnemyEncounterTier::MajorBoss && matched;
}

[[nodiscard]] constexpr EnemyEncounterTier ClassifyScriptedEncounterId(i32 encounter_id) noexcept {
    using T = EnemyEncounterTier;
    constexpr std::array<T, static_cast<core::usize>(kRetailEncounterCount)> kTable{{
        T::Normal,        // 0: Random
        T::ScriptedEvent, // 1: Gary/Mogu
        T::ScriptedEvent, // 2: Nue Mount Glaus
        T::MajorBoss,     // 3: Nue Cave
        T::Normal,        // 4: Miner/Engineer
        T::Normal,        // 5: Engineer/Foreman
        T::Normal,        // 6: Miner/Foreman
        T::MiniBoss,      // 7: Worker/Operator
        T::MiniBoss,      // 8: Torast
        T::MiniBoss,      // 9: Kassen
        T::MiniBoss,      // 10: Galtel
        T::MiniBoss,      // 11: Doksen
        T::MajorBoss,     // 12: Amalgam
        T::ScriptedEvent, // 13: Balio/Sunder Capture
        T::MiniBoss,      // 14: Rocky
        T::MiniBoss,      // 15: Pooch
        T::MajorBoss,     // 16: Balio/Sunder Rescue
        T::MajorBoss,     // 17: Mutant
        T::MiniBoss,      // 18: Contest Claw
        T::MiniBoss,      // 19: Contest Cawer
        T::MiniBoss,      // 20: Contest Patrio
        T::MajorBoss,     // 21: Contest Emitai
        T::MajorBoss,     // 22: Contest Garr
        T::MiniBoss,      // 23: Bully
        T::MajorBoss,     // 24: Stallion
        T::ScriptedEvent, // 25: Beyd Training 1
        T::ScriptedEvent, // 26: Beyd Training 2
        T::MiniBoss,      // 27: Beyd/Zig Duel
        T::MajorBoss,     // 28: Gazer
        T::MajorBoss,     // 29: Dolphin
        T::MajorBoss,     // 30: Gisshan
        T::MajorBoss,     // 31: Garr Angel Tower
        T::MajorBoss,     // 32: Dragon Zombie
        T::MajorBoss,     // 33: Weretiger
        T::MajorBoss,     // 34: Mikba
        T::MajorBoss,     // 35: Gaist
        T::MajorBoss,     // 36: Angler
        T::MajorBoss,     // 37: Elder
        T::MajorBoss,     // 38: Ammonite
        T::MiniBoss,      // 39: Sample 1
        T::MiniBoss,      // 40: Sample 2
        T::MiniBoss,      // 41: Sample 3
        T::MiniBoss,      // 42: Sample 4
        T::MiniBoss,      // 43: Sample 5
        T::MiniBoss,      // 44: Sample 6
        T::MiniBoss,      // 45: Sample 7
        T::MiniBoss,      // 46: Sample 8
        T::MiniBoss,      // 47: Sample 9
        T::MiniBoss,      // 48: Sample 10
        T::MajorBoss,     // 49: Manmo
        T::MajorBoss,     // 50: Chimera
        T::MajorBoss,     // 51: Arwan
        T::SuperBoss,     // 52: Dragon Lord
        T::MiniBoss,      // 53: Huge Slug
        T::MiniBoss,      // 54: Shroom
        T::SuperBoss,     // 55: Myria
    }};
    if (encounter_id < 0 || encounter_id >= kRetailEncounterCount) return T::MajorBoss;
    return kTable[static_cast<core::usize>(encounter_id)];
}

[[nodiscard]] constexpr EnemyEncounterTier ClassifyEnemyEncounterTier(i32 encounter_id, u8 enemy_type = 0u,
                                                                      bool has_boss_hook = false) noexcept {
    // Explicit ScriptedEvent encounters take precedence over enemy_type overrides.
    if (encounter_id > encounter_ids::kRandom && encounter_id < kRetailEncounterCount &&
        ClassifyScriptedEncounterId(encounter_id) == EnemyEncounterTier::ScriptedEvent) {
        return EnemyEncounterTier::ScriptedEvent;
    }
    if (enemy_type == enemy_ids::kGooNormal) return EnemyEncounterTier::Normal;
    bool matched = false;
    const EnemyEncounterTier override_tier = ClassifyEnemyTypeOverride(enemy_type, matched);
    if (matched) return override_tier;
    if (encounter_id == encounter_ids::kRandom) {
        return has_boss_hook ? EnemyEncounterTier::MajorBoss : EnemyEncounterTier::Normal;
    }
    if (encounter_id >= kRetailEncounterCount || encounter_id < 0) {
        return EnemyEncounterTier::MajorBoss;
    }
    return ClassifyScriptedEncounterId(encounter_id);
}

[[nodiscard]] constexpr EnemyEncounterTier ResolveEnemyEncounterTier(EnemyEncounterTier explicit_tier,
                                                                     BossScalingMode mode) noexcept {
    if (explicit_tier == EnemyEncounterTier::ScriptedEvent) return EnemyEncounterTier::ScriptedEvent;
    if (!IsBossEncounterTier(explicit_tier)) return explicit_tier;
    if (mode == BossScalingMode::Native) return EnemyEncounterTier::ScriptedEvent;
    if (mode == BossScalingMode::LevelMatched) return EnemyEncounterTier::Normal;
    return explicit_tier;
}

[[nodiscard]] constexpr const TierExponentSpec& ExponentsForTier(EnemyEncounterTier tier) noexcept {
    const auto idx = static_cast<core::usize>(tier);
    return idx < kEncounterTierExponents.size() ? kEncounterTierExponents[idx] : kEncounterTierExponents[0];
}

[[nodiscard]] constexpr const ScalingFormulaProfile& FormulaProfile(ScalingFormula formula) noexcept {
    const auto idx = static_cast<core::usize>(formula);
    return idx < kScalingFormulaProfiles.size() ? kScalingFormulaProfiles[idx] : kScalingFormulaProfiles[1];
}

[[nodiscard]] constexpr ScalingFormula ScalingFormulaFromCurve(sim::ScaleCurve curve) noexcept {
    switch (curve) {
    case sim::ScaleCurve::Classic:
        return ScalingFormula::Classic;
    case sim::ScaleCurve::Revamped:
        return ScalingFormula::Balanced;
    case sim::ScaleCurve::Surge:
        return ScalingFormula::Dynamic;
    }
    return ScalingFormula::Balanced;
}

[[nodiscard]] constexpr i32 MaxExtraPackForMode(EnemyPackScaling mode) noexcept {
    switch (mode) {
    case EnemyPackScaling::Off:
        return 0;
    case EnemyPackScaling::Subtle:
        return kPackSubtleMaxExtra;
    case EnemyPackScaling::Balanced:
        return kPackBalancedMaxExtra;
    case EnemyPackScaling::Swarm:
        return kPackSwarmMaxExtra;
    case EnemyPackScaling::Adaptive:
        return kPackAdaptiveMaxExtra;
    }
    return 0;
}

} // namespace bof3::systems
