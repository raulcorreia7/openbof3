#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/post_battle_recovery.hpp>

#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace bof3::systems;

constexpr i64 kBaseLevel = 10;
constexpr i64 kDoubleLevel = 20;
constexpr i64 kHighTargetLevel = 130;
constexpr u32 kBasePackCount = 6u;
constexpr i64 kLargeBaseHp = 5000;
constexpr i64 kLargeBasePower = 450;
constexpr i64 kLargeBaseMagic = 320;
constexpr i64 kLargeBaseHeal = -240;

} // namespace

TEST_CASE("enemy_scaling covers anchored ScaleEnemyStat, ScaleReward, and unbounded ceilings") {
    CHECK(EnemyStatExponent(EnemyStatKind::Hp) == doctest::Approx(kEnemyHpExponent));
    CHECK(EnemyStatExponent(EnemyStatKind::Ap) == doctest::Approx(kEnemyApExponent));
    CHECK(EnemyStatExponent(EnemyStatKind::Power) == doctest::Approx(kEnemyCoreStatExponent));
    CHECK(EnemyStatExponent(EnemyStatKind::Defense) == doctest::Approx(kEnemyDefenseExponent));
    CHECK(EnemyStatExponent(EnemyStatKind::Agility) == doctest::Approx(kEnemyAgiExponent));
    CHECK(kEnemyDefenseExponent < kEnemyCoreStatExponent);

    // Anchored level ratio: (20 + 2) / (10 + 2) = 22 / 12.
    const f64 expected_ratio =
        (static_cast<f64>(kDoubleLevel) + kEnemyLevelAnchor) / (static_cast<f64>(kBaseLevel) + kEnemyLevelAnchor);
    CHECK(EvalAnchoredLevelRatio(kDoubleLevel, kBaseLevel, ScalingFormula::Classic) == doctest::Approx(expected_ratio));
    const i64 expected_hp = static_cast<i64>(std::llround(1000.0 * std::pow(expected_ratio, kEnemyHpExponent)));
    const i64 hp2x = ScaleEnemyStat({1000, EnemyStatKind::Hp, kBaseLevel, kDoubleLevel, sim::ScaleCurve::Classic});
    CHECK(hp2x >= expected_hp - 1);
    CHECK(hp2x <= expected_hp + 1);
    CHECK(ScaleEnemyStat({kSentinelVitalValue, EnemyStatKind::Hp, kBaseLevel, kHighTargetLevel}) ==
          kSentinelVitalValue);

    CHECK(ScaleReward({100, RewardKind::Exp, kBaseLevel, kDoubleLevel, 4, 0, 0u, sim::ScaleCurve::Classic}) > 300);
    CHECK(ScaleReward({100, RewardKind::Zenny, kBaseLevel, kDoubleLevel, 4, 0, 0u, sim::ScaleCurve::Classic}) > 250);
    CHECK(ScaleReward({kBasePackCount, RewardKind::PackCount, kBaseLevel, kHighTargetLevel, 4, 0}) == kBasePackCount);
    CHECK(ScaleReward({0, RewardKind::Reinforcements, kBaseLevel, kHighTargetLevel, 4, 0}) == 0);
    CHECK(EvalEncounterDifficultyPct(0, 0u) == 100);
    CHECK(EvalEncounterDifficultyPct(20, 4u) == 124);

    EnemyScalingConfig cfg{};
    cfg.enabled = true;
    BaseAttributes base{};
    base.level = kBaseLevel;
    base.max_hp = kLargeBaseHp;
    base.max_ap = 600;
    base.power = kLargeBasePower;
    base.defense = 400;
    base.agility = 350;
    base.intelligence = 420;
    base.luck = 150;
    const ScaledEnemyResult scaled = ScaleEnemyAttributes(base, kHighTargetLevel, kBasePackCount, cfg);
    CHECK(scaled.scaled_stats.power > 999);
    CHECK(scaled.scaled_stats.max_hp > 9999);
    CHECK(scaled.scaled_stats.max_ap > 999);
    CHECK(scaled.scaled_stats.intelligence > 999);
    CHECK(scaled.scaled_stats.defense < scaled.scaled_stats.power);
}

TEST_CASE("enemy_scaling classifies all 56 retail encounter IDs and enemy ID overrides") {
    // Random encounter defaults to Normal unless boss hook is present.
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom) == EnemyEncounterTier::Normal);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, 0u, true) == EnemyEncounterTier::MajorBoss);

    // Enemy ID overrides.
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kDodaiA) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kDodaiB) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kBeydA) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kBeydB) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kNina) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kBerserker) == EnemyEncounterTier::SuperBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kArchMage) == EnemyEncounterTier::SuperBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kGooKing) == EnemyEncounterTier::SuperBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kDrak) == EnemyEncounterTier::SuperBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kMyria, enemy_ids::kGooNormal) == EnemyEncounterTier::Normal);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kBossGoblin) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kGooTitan) == EnemyEncounterTier::MiniBoss);
    for (u8 id = enemy_ids::kSampleFirst; id <= enemy_ids::kSampleLast; ++id) {
        CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, id) == EnemyEncounterTier::MiniBoss);
    }

    // All 56 retail encounter IDs (0..55) classify deterministically.
    for (i32 enc = 0; enc < kRetailEncounterCount; ++enc) {
        const EnemyEncounterTier tier = ClassifyEnemyEncounterTier(enc);
        CHECK(static_cast<u8>(tier) <= static_cast<u8>(EnemyEncounterTier::SuperBoss));
    }
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kMinerEngineer) == EnemyEncounterTier::Normal);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kGaryMogu) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kNueMountGlaus) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kNueCave) == EnemyEncounterTier::MajorBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kWorkerOperator) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRocky) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kPooch) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kBully) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kBalioSunderCapture) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kBalioSunderCapture, 0x41u) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kBalioSunderRescue, 0x41u) == EnemyEncounterTier::MajorBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kBeydTraining1) == EnemyEncounterTier::ScriptedEvent);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kTorast) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kContestEmitai) == EnemyEncounterTier::MajorBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kContestGarr) == EnemyEncounterTier::MajorBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kBeydZigDuel) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kSample1) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kManmo) == EnemyEncounterTier::MajorBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kChimera) == EnemyEncounterTier::MajorBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kHugeSlug) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kShroom) == EnemyEncounterTier::MiniBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kMyria) == EnemyEncounterTier::SuperBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kDragonLord) == EnemyEncounterTier::SuperBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kDragonLord) == EnemyEncounterTier::SuperBoss);
    CHECK(ClassifyEnemyEncounterTier(encounter_ids::kRandom, enemy_ids::kMyria) == EnemyEncounterTier::SuperBoss);
    CHECK(IsMajorBossEnemy(0x41u));
    CHECK(static_cast<u8>(EnemyFamily::Dragon) == 1u);
    CHECK(static_cast<u8>(EnemyFamily::Demon) == 4u);
    CHECK(ClassifyEnemyEncounterTier(56) == EnemyEncounterTier::MajorBoss);

    CHECK_FALSE(IsBossEncounterTier(EnemyEncounterTier::Normal));
    CHECK_FALSE(IsBossEncounterTier(EnemyEncounterTier::ScriptedEvent));
    CHECK(IsBossEncounterTier(EnemyEncounterTier::MiniBoss));
    CHECK(IsBossEncounterTier(EnemyEncounterTier::MajorBoss));
    CHECK(IsBossEncounterTier(EnemyEncounterTier::SuperBoss));

    // Boss scaling mode resolution.
    CHECK(ResolveEnemyEncounterTier(EnemyEncounterTier::SuperBoss, BossScalingMode::Native) ==
          EnemyEncounterTier::ScriptedEvent);
    CHECK(ResolveEnemyEncounterTier(EnemyEncounterTier::SuperBoss, BossScalingMode::LevelMatched) ==
          EnemyEncounterTier::Normal);
    CHECK(ResolveEnemyEncounterTier(EnemyEncounterTier::SuperBoss, BossScalingMode::TieredBosses) ==
          EnemyEncounterTier::SuperBoss);
    CHECK(ResolveEnemyEncounterTier(EnemyEncounterTier::ScriptedEvent, BossScalingMode::TieredBosses) ==
          EnemyEncounterTier::ScriptedEvent);
}

TEST_CASE("enemy_scaling covers 5 formulas, overdrive_boost, DEF < PWR tiers, and Normal-only pack scaling") {
    // Tier exponents satisfy Normal < MiniBoss < MajorBoss < SuperBoss and DEF < PWR.
    const auto& n = ExponentsForTier(EnemyEncounterTier::Normal);
    const auto& mb = ExponentsForTier(EnemyEncounterTier::MiniBoss);
    const auto& maj = ExponentsForTier(EnemyEncounterTier::MajorBoss);
    const auto& sup = ExponentsForTier(EnemyEncounterTier::SuperBoss);
    CHECK(n.hp < mb.hp);
    CHECK(mb.hp < maj.hp);
    CHECK(maj.hp < sup.hp);
    CHECK(n.defense < n.power);
    CHECK(mb.defense < mb.power);
    CHECK(maj.defense < maj.power);
    CHECK(sup.defense < sup.power);

    // ScriptedEvent stats never scale.
    CHECK(ScaleEnemyStat({500, EnemyStatKind::Hp, 10, 100, sim::ScaleCurve::Revamped, 16, false, true,
                          EnemyEncounterTier::ScriptedEvent}) == 500);

    // Hyperbolic bounded player bonus stays strictly below cap + overdrive.
    CHECK(EvalBoundedPlayerBonusPct(100000, 100, 48, false) <= 48);
    CHECK(EvalBoundedPlayerBonusPct(100000, 100, 65, true) > EvalBoundedPlayerBonusPct(100000, 100, 65, false));

    // All 5 formulas have distinct profiles and Overdrive boosts boss pressure and player caps.
    const auto& classic = FormulaProfile(ScalingFormula::Classic);
    const auto& balanced = FormulaProfile(ScalingFormula::Balanced);
    const auto& dynamic = FormulaProfile(ScalingFormula::Dynamic);
    const auto& tactical = FormulaProfile(ScalingFormula::Tactical);
    const auto& overdrive = FormulaProfile(ScalingFormula::Overdrive);
    CHECK(classic.party_edge_pct == 4);
    CHECK(classic.boss_pressure_mul == doctest::Approx(1.00));
    CHECK(balanced.party_edge_pct == 10);
    CHECK(balanced.boss_pressure_mul == doctest::Approx(1.00));
    CHECK(dynamic.mid_curve_boost == doctest::Approx(0.12));
    CHECK(dynamic.boss_pressure_mul == doctest::Approx(1.00));
    CHECK(tactical.party_edge_pct == 6);
    CHECK(tactical.boss_pressure_mul == doctest::Approx(1.04));
    CHECK(overdrive.mid_curve_boost == doctest::Approx(0.16));
    CHECK(overdrive.boss_pressure_mul == doctest::Approx(1.06));
    CHECK(overdrive.skill_cap_pct == 65);
    CHECK(overdrive.magic_cap_pct == 75);
    CHECK(overdrive.heal_cap_pct == 70);
    CHECK(overdrive.party_edge_pct == 10);

    // Piecewise effective growth level anchors early curve and softens post-40 and post-99 slopes.
    CHECK(EvalEffectiveGrowthLevel(10.0) == doctest::Approx(12.0));
    CHECK(EvalEffectiveGrowthLevel(40.0) == doctest::Approx(42.0));
    CHECK(EvalEffectiveGrowthLevel(99.0) == doctest::Approx(58.52));
    CHECK(EvalEffectiveGrowthLevel(255.0) == doctest::Approx(80.36));

    // Pack scaling defaults Off and only affects Normal random encounters.
    EnemyScalingConfig cfg{};
    CHECK(cfg.enemy_pack_scaling == EnemyPackScaling::Off);
    CHECK(ComputeEnemyPackDelta(EnemyPackScaling::Off, 0, EnemyEncounterTier::Normal, 10, 50, 4, 8) == 0u);
    CHECK(ComputeEnemyPackDelta(EnemyPackScaling::Subtle, 0, EnemyEncounterTier::Normal, 10, 50, 4, 8) == 1u);
    CHECK(ComputeEnemyPackDelta(EnemyPackScaling::Balanced, 0, EnemyEncounterTier::Normal, 10, 50, 4, 8) == 2u);
    CHECK(ComputeEnemyPackDelta(EnemyPackScaling::Swarm, 0, EnemyEncounterTier::Normal, 10, 50, 4, 8) == 3u);
    CHECK(ComputeEnemyPackDelta(EnemyPackScaling::Swarm, encounter_ids::kMyria, EnemyEncounterTier::Normal, 10, 50, 4,
                                8) == 0u);
    CHECK(ComputeEnemyPackDelta(EnemyPackScaling::Swarm, encounter_ids::kRandom, EnemyEncounterTier::MajorBoss, 10, 50,
                                4, 8) == 0u);
}

TEST_CASE("enemy_scaling prevents double/triple dipping and preserves opposed/triage rules") {
    EnemyScalingConfig cfg{};
    cfg.enabled = true;
    cfg.formula = ScalingFormula::Classic;

    CHECK(ScaleEnemyAbilityValue(kLargeBasePower, EnemyAbilityKind::Physical, kBaseLevel, kHighTargetLevel, cfg) ==
          kLargeBasePower);
    CHECK(ScaleEnemyAbilityValue(kLargeBaseMagic, EnemyAbilityKind::Breath, kBaseLevel, kHighTargetLevel, cfg) ==
          kLargeBaseMagic);
    CHECK(ScaleEnemyAbilityValue(50, EnemyAbilityKind::PercentHp, kBaseLevel, kHighTargetLevel, cfg) == 50);
    CHECK(ScaleEnemyAbilityValue(1, EnemyAbilityKind::InstantDeath, kBaseLevel, kHighTargetLevel, cfg) == 1);

    const i64 magic_scaled =
        ScaleEnemyAbilityValue(kLargeBaseMagic, EnemyAbilityKind::Magic, kBaseLevel, kHighTargetLevel, cfg);
    CHECK(magic_scaled > kLargeBaseMagic);
    CHECK(ScaleEnemyAbilityValue(kLargeBaseMagic, EnemyAbilityKind::Dragon, kBaseLevel, kHighTargetLevel, cfg) ==
          magic_scaled);

    // Enemy spell caster does not triple-dip by stacking caster INT bonus on top of scaled ability value.
    ResolvedAttributes low_int{};
    low_int.intelligence = 10;
    ResolvedAttributes high_int{};
    high_int.intelligence = 500;
    const i64 enemy_low = ScaleAbilityDamage({200,
                                              EnemyAbilityKind::Magic,
                                              10,
                                              40,
                                              low_int,
                                              {},
                                              StatKind::Intelligence,
                                              StatKind::Intelligence,
                                              0,
                                              100,
                                              0,
                                              false,
                                              false,
                                              sim::ScaleCurve::Classic,
                                              0,
                                              false,
                                              true});
    const i64 enemy_high = ScaleAbilityDamage({200,
                                               EnemyAbilityKind::Magic,
                                               10,
                                               40,
                                               high_int,
                                               {},
                                               StatKind::Intelligence,
                                               StatKind::Intelligence,
                                               0,
                                               100,
                                               0,
                                               false,
                                               false,
                                               sim::ScaleCurve::Classic,
                                               0,
                                               false,
                                               true});
    CHECK(enemy_low == enemy_high);

    // Bounded opposed factor and 100% neutral when Off/zero.
    CHECK(EvalOpposedFactorPct(100, 100, 0) == 100);
    CHECK(EvalOpposedFactorPct(10000, 1, 100) <= kOpposedMaxPct);
    CHECK(EvalOpposedFactorPct(1, 10000, 100) >= kOpposedMinPct);

    // High defender INT resists spells; high defender DEF mitigates physical.
    ResolvedAttributes atk{};
    atk.power = 200;
    atk.intelligence = 200;
    CombatantSnapshot low_res{.level = 20, .defense = 50, .intelligence = 50, .valid = true};
    CombatantSnapshot high_res{.level = 20, .defense = 500, .intelligence = 500, .valid = true};
    CHECK(ScaleAbilityDamage({300, EnemyAbilityKind::Magic, 10, 10, atk, high_res, StatKind::Intelligence,
                              StatKind::Intelligence, 0, 20}) <
          ScaleAbilityDamage({300, EnemyAbilityKind::Magic, 10, 10, atk, low_res, StatKind::Intelligence,
                              StatKind::Intelligence, 0, 20}));
    CHECK(ScaleAbilityDamage({300, EnemyAbilityKind::Physical, 10, 10, atk, high_res, StatKind::Power, StatKind::Power,
                              20, 0}) < ScaleAbilityDamage({300, EnemyAbilityKind::Physical, 10, 10, atk, low_res,
                                                            StatKind::Power, StatKind::Power, 20, 0}));

    // Defensive opposed-modifier caps: enemy physical <= 100%, enemy magic/dragon/drain <= 112%.
    ResolvedAttributes huge_atk{};
    huge_atk.power = 10000;
    huge_atk.intelligence = 10000;
    CombatantSnapshot fragile{.level = 10, .defense = 1, .intelligence = 1, .is_party = true, .valid = true};
    CHECK(ScaleAbilityDamage({300, EnemyAbilityKind::Physical, 10, 10, huge_atk, fragile, StatKind::Power,
                              StatKind::Power, 100, 0}) <= 300);
    CHECK(ScaleAbilityDamage({300, EnemyAbilityKind::Magic, 10, 10, huge_atk, fragile, StatKind::Intelligence,
                              StatKind::Intelligence, 0, 100}) <= 336);

    // Triage boosts healing on critically wounded targets and dedup prevents double-scaling.
    CombatantSnapshot healthy{.hp = 1000, .max_hp = 1000, .valid = true};
    CombatantSnapshot critical{.hp = 100, .max_hp = 1000, .valid = true};
    CHECK(EvalTriageUrgencyPct(100, 1000) > EvalTriageUrgencyPct(900, 1000));
    CHECK(ScaleHealAmount({kLargeBaseHeal, 10, 10, 100, 0, 0, critical, 0}) <
          ScaleHealAmount({kLargeBaseHeal, 10, 10, 100, 0, 0, healthy, 0}));
    CHECK(ScaleHealAmount({kLargeBaseHeal, kBaseLevel, kHighTargetLevel, 0, 0, 0, {}, 0, false, false, true}) ==
          kLargeBaseHeal);
}

TEST_CASE("enemy_scaling DragonTrial and SpellCrit remain accurate and bounded") {
    const DragonTrialProfile neutral = EvalDragonTrialProfile(0, 200, 255);
    CHECK(neutral.hp_mul == doctest::Approx(1.0));
    CHECK(neutral.core_stat_mul == doctest::Approx(1.0));
    CHECK(neutral.exp_mul == doctest::Approx(1.0));
    CHECK(neutral.progression_mul == doctest::Approx(1.0));
    CHECK(neutral.pack_delta == 0);
    CHECK(neutral.rate_bonus_pct == 0);

    CHECK(EvalHyperbolicCap(0.0, 50.0, kMagicWardHalfK) == doctest::Approx(0.0));
    CHECK(EvalHyperbolicCap(250.0, 50.0, kMagicWardHalfK) == doctest::Approx(25.0));
    CHECK(EvalHyperbolicCap(100000.0, 50.0, kMagicWardHalfK) < 50.0);

    const DragonTrialProfile kaiser16 = EvalDragonTrialProfile(16);
    CHECK(kaiser16.hp_mul == doctest::Approx(std::pow(1.10, 16.0)));
    CHECK(kaiser16.ap_mul == doctest::Approx(std::pow(1.06, 16.0)));
    CHECK(kaiser16.core_stat_mul == doctest::Approx(std::pow(1.032, 16.0)));
    CHECK(kaiser16.def_mul == doctest::Approx(std::pow(1.016, 16.0)));
    CHECK(kaiser16.agi_mul == doctest::Approx(std::pow(1.015, 16.0)));
    CHECK(kaiser16.ability_mul == doctest::Approx(std::pow(1.035, 16.0)));
    CHECK(kaiser16.exp_mul == doctest::Approx(std::pow(1.14, 16.0)));
    CHECK(kaiser16.zenny_mul == doctest::Approx(std::pow(1.12, 16.0)));
    CHECK(kaiser16.pack_delta == 4);
    CHECK(kaiser16.rate_bonus_pct == 128);
    CHECK(EvalDragonTrialProfile(20).hp_mul > kaiser16.hp_mul);
    CHECK(DragonTrialStatMultiplier(kaiser16, false, false, false, true) == doctest::Approx(kaiser16.def_mul));

    // Post-99 logarithmic Dragon Trial progression activates only when both levels > 99 and tier > 0.
    CHECK(EvalDragonTrialProgression(16, 99, 255) == doctest::Approx(1.0));
    CHECK(EvalDragonTrialProgression(16, 149, 99) == doctest::Approx(1.0));
    CHECK(EvalDragonTrialProgression(0, 200, 255) == doctest::Approx(1.0));
    CHECK(EvalDragonTrialProgression(16, 149, 255) == doctest::Approx(1.0 + (0.08 * std::log(2.0))));

    // Negative Whelp tiers scale gently and clamp rewards at 0.70.
    const DragonTrialProfile whelp3 = EvalDragonTrialProfile(-3);
    CHECK(whelp3.hp_mul == doctest::Approx(std::pow(0.86, 3.0)));
    CHECK(whelp3.def_mul == doctest::Approx(std::pow(0.92, 3.0)));
    CHECK(whelp3.agi_mul == doctest::Approx(std::pow(0.95, 3.0)));
    CHECK(whelp3.exp_mul == doctest::Approx(std::pow(0.94, 3.0)));
    CHECK(EvalDragonTrialProfile(-10).exp_mul == doctest::Approx(0.70));

    // Boss Dragon Trial bonus (+0.012 HP, +0.006 PWR/INT/Ability) and heroic boost (1.03) never affect DEF/AP/AGI.
    const i64 boss_def_base =
        ScaleEnemyStat({1000, EnemyStatKind::Defense, 10, 10, sim::ScaleCurve::Classic, 10, true, true,
                        EnemyEncounterTier::MajorBoss, BossScalingMode::TieredBosses, ScalingFormula::Classic, false});
    const i64 boss_def_od =
        ScaleEnemyStat({1000, EnemyStatKind::Defense, 10, 10, sim::ScaleCurve::Classic, 10, true, true,
                        EnemyEncounterTier::MajorBoss, BossScalingMode::TieredBosses, ScalingFormula::Classic, true});
    CHECK(boss_def_base == static_cast<i64>(std::llround(1000.0 * std::pow(1.016, 10.0))));
    CHECK(boss_def_od == boss_def_base);
    const i64 boss_hp_base =
        ScaleEnemyStat({1000, EnemyStatKind::Hp, 10, 10, sim::ScaleCurve::Classic, 10, true, true,
                        EnemyEncounterTier::MajorBoss, BossScalingMode::TieredBosses, ScalingFormula::Classic, false});
    const i64 boss_hp_od =
        ScaleEnemyStat({1000, EnemyStatKind::Hp, 10, 10, sim::ScaleCurve::Classic, 10, true, true,
                        EnemyEncounterTier::MajorBoss, BossScalingMode::TieredBosses, ScalingFormula::Classic, true});
    CHECK(boss_hp_base == static_cast<i64>(std::llround(1000.0 * std::pow(1.10, 10.0) * 1.12)));
    CHECK(boss_hp_od == static_cast<i64>(std::llround(1000.0 * std::pow(1.10, 10.0) * 1.12 * 1.03)));
    CHECK_FALSE(HeroicBoostActive(ScalingFormula::Overdrive, true));
    CHECK(HeroicBoostActive(ScalingFormula::Balanced, true));
    CHECK(ComputeEnemyPackDelta(EnemyPackScaling::Adaptive, encounter_ids::kRandom, EnemyEncounterTier::Normal, 10, 50,
                                4, 16) == 4u);

    CHECK(EvalSpellCritChancePct({.base_pct = 0}) == 0);
    CHECK(EvalSpellCritChancePct({.base_pct = 100}) == 100);
    CHECK(EvalSpellCritChancePct({.base_pct = 10, .caster_int = 100, .target_int = 20, .is_party = true}) >
          EvalSpellCritChancePct({.base_pct = 10, .caster_int = 20, .target_int = 100, .is_party = false}));
    CHECK(EvalSpellCritChancePct({.base_pct = 70, .caster_int = 500, .target_int = 1, .is_party = true}) ==
          kSpellCritMaxNonGuaranteedPct);
    CHECK(ApplySpellCritDamage(100) == 150);
    CHECK(ApplySpellCritDamage(100, 120) == 120);

    // Neutral Standard tier with no level delta leaves boss rewards untouched.
    CHECK(ScaleReward({100, RewardKind::Exp, 10, 10, 4, 0, 0u, sim::ScaleCurve::Classic, 0, true}) == 100);
}

TEST_CASE("post_battle_recovery covers Cleanse, Revive, Full across active and benched members") {
    entt::registry reg;
    RegisterStatReactors(reg);
    PartyRoster roster;

    const auto make_member = [&](bool active, i64 hp, u32 status, i32 fatigue) {
        const entt::entity e = reg.create();
        reg.emplace<BaseAttributes>(e, BaseAttributes{.max_hp = 1000, .max_ap = 200});
        reg.emplace<Vitals>(e, Vitals{hp, 10, 0.0, kDefaultAtbThreshold});
        reg.emplace<PartyCondition>(e, PartyCondition{status, fatigue, 10, 100, true});
        (void)AttachModifier(
            reg, e, StatModifier{core::StrID{"debuff.fatigue"}, entt::null, StatKind::MaxHp, ModifierOp::Flat, -300.0});
        REQUIRE(AddPartyMember(roster, e, active));
        return e;
    };

    const entt::entity ko_active = make_member(true, 0, kStatusKo | kAllNegativeStatusMask | kStatusLowHp, 5);
    const entt::entity benched = make_member(false, 600, kStatusPenaltyDrain | kStatusLowHp, 4);
    (void)ResolveDirtyStats(reg);
    CHECK(reg.get<ResolvedAttributes>(ko_active).max_hp == 700);
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Full, BattleOutcome::Defeat) == 0u);
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Cleanse, BattleOutcome::Victory) == 2u);
    CHECK(reg.get<ResolvedAttributes>(ko_active).max_hp == 1000);
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Revive, BattleOutcome::ReturnToArea) == 2u);
    CHECK(reg.get<Vitals>(ko_active).hp == 1);
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Full, BattleOutcome::Victory) == 2u);
    CHECK(reg.get<Vitals>(ko_active).hp == 1000);
    CHECK(reg.get<Vitals>(benched).ap == 200);
}

TEST_CASE("enemy_scaling covers items, regen, hazards, economy, agile crits, and ECS reactive updates") {
    CHECK(ClampNonLethalHp(-12) == 1);
    CHECK(ClampNonLethalAp(-5) == 0);
    CHECK(ScaleItemEffect({100, ItemEffectKind::HpHeal, 50, 800, 999}) == 100);
    CHECK(ScaleRegenStep({20, 800, 0, 0, 0}) == 20);
    CHECK(ScaleHazardDamage({15, 4000, false}) == 15);
    CHECK(ScaleEconomyPrice({500, EconomyKind::ShopBuy, 100}) == 500);
    CHECK(ScaleAdventureRate({500, AdventureRateKind::CasinoPayout, 100}) == 500);
    CHECK(ScaleItemEffect({100, ItemEffectKind::HpHeal, 200, 3996, 999, {}, kBaseLevel, kBaseLevel, 20}) > 200);
    CHECK(ScaleRegenStep({-100, 2000, 0, 0, 0, true}) > ScaleRegenStep({-100, 2000, 0, 0, 0, false}));
    CHECK(ScaleHazardDamage({20, 3996, true, true}) < ScaleHazardDamage({20, 3996, true, false}));
    CHECK(ScaleEconomyPrice({500, EconomyKind::InnCost, 150}) == 750);
    CHECK(ScaleAdventureRate({100, AdventureRateKind::DropRate, 100, 100, 400, 0, 0u}) <
          ScaleAdventureRate({100, AdventureRateKind::DropRate, 100, 400, 100, 0, 0u}));

    // Full-spectrum ScalingFormulaProfile differentiation across all domains.
    CHECK(ScalePlayerLevelUpGain(20, ScalingFormula::Classic, false) == 20);
    CHECK(ScalePlayerLevelUpGain(20, ScalingFormula::Overdrive, false) >
          ScalePlayerLevelUpGain(20, ScalingFormula::Dynamic, false));
    CHECK(ScalePlayerLevelUpGain(20, ScalingFormula::Overdrive, true) ==
          ScalePlayerLevelUpGain(20, ScalingFormula::Overdrive, false));
    CHECK(ScalePlayerLevelUpGain(20, ScalingFormula::Dynamic, true) >
          ScalePlayerLevelUpGain(20, ScalingFormula::Dynamic, false));
    CHECK(ScaleEnemyStat({1000, EnemyStatKind::Power, 10, 50, sim::ScaleCurve::Revamped, 0, false, true,
                          EnemyEncounterTier::Normal, BossScalingMode::TieredBosses, ScalingFormula::Overdrive}) >
          ScaleEnemyStat({1000, EnemyStatKind::Power, 10, 50, sim::ScaleCurve::Revamped, 0, false, true,
                          EnemyEncounterTier::Normal, BossScalingMode::TieredBosses, ScalingFormula::Classic}));
    CHECK(ScaleReward({100, RewardKind::Exp, 10, 10, 4, 0, 0u, sim::ScaleCurve::Revamped, 4, false, true,
                       EnemyEncounterTier::Normal, EnemyPackScaling::Off, encounter_ids::kRandom,
                       ScalingFormula::Overdrive}) >
          ScaleReward({100, RewardKind::Exp, 10, 10, 4, 0, 0u, sim::ScaleCurve::Revamped, 4, false, true,
                       EnemyEncounterTier::Normal, EnemyPackScaling::Off, encounter_ids::kRandom,
                       ScalingFormula::Classic}));
    CHECK(ScaleItemEffect({.amount = 100,
                           .kind = ItemEffectKind::Offensive,
                           .user_int = 40,
                           .base_level = 10,
                           .effective_level = 10,
                           .scaling_pct = 100,
                           .favored_party = true,
                           .source = ItemUseSource::WeaponEffect,
                           .user_pwr = 400,
                           .formula = ScalingFormula::Overdrive}) >
          ScaleItemEffect({.amount = 100,
                           .kind = ItemEffectKind::Offensive,
                           .user_int = 40,
                           .base_level = 10,
                           .effective_level = 10,
                           .scaling_pct = 100,
                           .favored_party = true,
                           .source = ItemUseSource::Consumable,
                           .user_pwr = 400,
                           .formula = ScalingFormula::Classic}));
    CHECK(ScaleRegenStep({.value = 100, .max_hp = 1000, .formula = ScalingFormula::Overdrive}) >
          ScaleRegenStep({.value = 100, .max_hp = 1000, .formula = ScalingFormula::Classic}));
    CHECK(ScaleAbilityDamage({.value = 100,
                              .kind = EnemyAbilityKind::PercentHp,
                              .favored_party = true,
                              .formula = ScalingFormula::Classic}) == 100);
    CHECK(ScaleAbilityDamage({.value = 100,
                              .kind = EnemyAbilityKind::PercentHp,
                              .favored_party = true,
                              .formula = ScalingFormula::Overdrive,
                              .overdrive_boost = true}) == 112);

    // DynamicDifficultyCoupling across growth, heals, items, buffs, and regen.
    const DynamicDifficultyCoupling dt16 = EvalDynamicDifficultyCoupling(16, false);
    CHECK(dt16.growth_bonus_pct == 4);
    CHECK(dt16.heal_item_mult == doctest::Approx(1.24));
    CHECK(dt16.buff_dt_bonus_pct == doctest::Approx(12.0));
    CHECK(dt16.regen_dt_mult == doctest::Approx(1.20));
    const DynamicDifficultyCoupling dt16_classic = EvalDynamicDifficultyCoupling(16, true);
    CHECK(dt16_classic.heal_item_mult == doctest::Approx(1.0 + (0.24 * 0.85)));
    CHECK(ScalePlayerLevelUpGain(100, ScalingFormula::Balanced, false, 16) == 108);
    CHECK(ScaleRegenStep({.value = 100, .max_hp = 1000, .formula = ScalingFormula::Balanced, .dragon_trial = 16}) >
          ScaleRegenStep({.value = 100, .max_hp = 1000, .formula = ScalingFormula::Balanced, .dragon_trial = 0}));

    EnemyScalingConfig cfg{};
    cfg.enabled = true;
    entt::registry reg;
    RegisterStatReactors(reg);
    const entt::entity foe = reg.create();
    reg.emplace<BaseAttributes>(foe,
                                BaseAttributes{.level = kBaseLevel, .max_hp = kLargeBaseHp, .power = kLargeBasePower});
    reg.emplace<Vitals>(foe, Vitals{kLargeBaseHp / 2, 20, 0.0, kDefaultAtbThreshold});
    ApplyUnboundedEnemyScaling(reg, foe, kHighTargetLevel, cfg);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(foe).power > 999);
    CHECK(std::abs(reg.get<Vitals>(foe).hp - (reg.get<ResolvedAttributes>(foe).max_hp / 2)) <= 1);
}
