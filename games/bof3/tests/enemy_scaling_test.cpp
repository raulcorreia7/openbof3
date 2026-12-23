#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/post_battle_recovery.hpp>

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

TEST_CASE("enemy_scaling covers ScaleEnemyStat, ScaleReward, and unbounded ceilings") {
    CHECK(EnemyStatExponent(EnemyStatKind::Hp) == doctest::Approx(kEnemyHpExponent));
    CHECK(EnemyStatExponent(EnemyStatKind::Ap) == doctest::Approx(kEnemyApExponent));
    CHECK(EnemyStatExponent(EnemyStatKind::Power) == doctest::Approx(kEnemyCoreStatExponent));
    CHECK(EnemyStatExponent(EnemyStatKind::Agility) == doctest::Approx(kEnemyAgiExponent));

    const i64 hp2x = ScaleEnemyStat({1000, EnemyStatKind::Hp, kBaseLevel, kDoubleLevel, sim::ScaleCurve::Classic});
    CHECK(hp2x >= 2248);
    CHECK(hp2x <= 2252);
    CHECK(ScaleEnemyStat({kSentinelVitalValue, EnemyStatKind::Hp, kBaseLevel, kHighTargetLevel}) ==
          kSentinelVitalValue);

    CHECK(ScaleReward({100, RewardKind::Exp, kBaseLevel, kDoubleLevel, 4, 0, 0u, sim::ScaleCurve::Classic}) == 480);
    CHECK(ScaleReward({100, RewardKind::Zenny, kBaseLevel, kDoubleLevel, 4, 0, 0u, sim::ScaleCurve::Classic}) >= 350);
    CHECK(ScaleReward({kBasePackCount, RewardKind::PackCount, kBaseLevel, kHighTargetLevel, 4, 0}) == 36);
    CHECK(ScaleReward({0, RewardKind::Reinforcements, kBaseLevel, kHighTargetLevel, 4, 0}) == 30);
    CHECK(EvalEncounterDifficultyPct(0, 0u) == 100);
    CHECK(EvalEncounterDifficultyPct(20, 4u) == 160);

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
}

TEST_CASE("enemy_scaling covers ScaleAbilityDamage, ScaleHealAmount, and closed-loop resistance/triage") {
    EnemyScalingConfig cfg{};
    cfg.enabled = true;
    cfg.curve = sim::ScaleCurve::Classic;

    CHECK(ScaleEnemyAbilityValue(kLargeBasePower, EnemyAbilityKind::Physical, kBaseLevel, kHighTargetLevel, cfg) ==
          kLargeBasePower);
    CHECK(ScaleEnemyAbilityValue(kLargeBaseMagic, EnemyAbilityKind::Breath, kBaseLevel, kHighTargetLevel, cfg) ==
          kLargeBaseMagic);
    CHECK(ScaleEnemyAbilityValue(50, EnemyAbilityKind::PercentHp, kBaseLevel, kHighTargetLevel, cfg) == 50);
    CHECK(ScaleEnemyAbilityValue(1, EnemyAbilityKind::InstantDeath, kBaseLevel, kHighTargetLevel, cfg) == 1);

    const i64 magic_scaled =
        ScaleEnemyAbilityValue(kLargeBaseMagic, EnemyAbilityKind::Magic, kBaseLevel, kHighTargetLevel, cfg);
    CHECK(magic_scaled > 999);
    CHECK(ScaleEnemyAbilityValue(kLargeBaseMagic, EnemyAbilityKind::Dragon, kBaseLevel, kHighTargetLevel, cfg) ==
          magic_scaled);

    // Bounded opposed factor [65, 150] and 100% neutral when Off/zero.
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

    // Triage boosts healing on critically wounded targets and dedup prevents double-scaling.
    CombatantSnapshot healthy{.hp = 1000, .max_hp = 1000, .valid = true};
    CombatantSnapshot critical{.hp = 100, .max_hp = 1000, .valid = true};
    CHECK(EvalTriageUrgencyPct(100, 1000) > EvalTriageUrgencyPct(900, 1000));
    CHECK(ScaleHealAmount({kLargeBaseHeal, 10, 10, 100, 0, 0, critical, 0}) <
          ScaleHealAmount({kLargeBaseHeal, 10, 10, 100, 0, 0, healthy, 0}));
    CHECK(ScaleHealAmount({kLargeBaseHeal, kBaseLevel, kHighTargetLevel, 0, 0, 0, {}, 0, false, false, true}) ==
          kLargeBaseHeal);
}

TEST_CASE("enemy_scaling DragonTrial covers Whelp (-5..-1), Standard (0), Brood (+1..+12), and Kaiser (+13..+16+)") {
    const DragonTrialProfile neutral = EvalDragonTrialProfile(0, 200, 255);
    CHECK(neutral.hp_mul == doctest::Approx(1.0));
    CHECK(neutral.core_stat_mul == doctest::Approx(1.0));
    CHECK(neutral.exp_mul == doctest::Approx(1.0));
    CHECK(neutral.progression_mul == doctest::Approx(1.0));
    CHECK(neutral.pack_delta == 0);
    CHECK(neutral.rate_bonus_pct == 0);

    // Hyperbolic magic ward cap stays strictly bounded below max_cap.
    CHECK(EvalHyperbolicCap(0.0, 50.0, kMagicWardHalfK) == doctest::Approx(0.0));
    CHECK(EvalHyperbolicCap(250.0, 50.0, kMagicWardHalfK) == doctest::Approx(25.0));
    CHECK(EvalHyperbolicCap(100000.0, 50.0, kMagicWardHalfK) < 50.0);

    const DragonTrialProfile kaiser16 = EvalDragonTrialProfile(16);
    CHECK(kaiser16.hp_mul > 24.0);
    CHECK(kaiser16.hp_mul < 24.2);
    CHECK(kaiser16.pack_delta == 4);
    CHECK(kaiser16.rate_bonus_pct == 128);
    CHECK(EvalDragonTrialProfile(20).hp_mul > kaiser16.hp_mul);

    // Logarithmic post-99 escalation ramps smoothly past Lv 99 under unlocked leveling.
    const f64 p30 = EvalDragonTrialProgression(16, 30, 99);
    const f64 p99 = EvalDragonTrialProgression(16, 99, 99);
    const f64 p180 = EvalDragonTrialProgression(16, 180, 255);
    CHECK(p30 == doctest::Approx(1.0));
    CHECK(p99 == doctest::Approx(1.15));
    CHECK(p180 > p99);
    CHECK(EvalDragonTrialProfile(16, 180, 255).exp_mul > EvalDragonTrialProfile(16, 99, 99).exp_mul);

    const DragonTrialProfile whelp5 = EvalDragonTrialProfile(-5);
    CHECK(whelp5.hp_mul < 0.38);
    CHECK(whelp5.core_stat_mul < 0.54);
    CHECK(whelp5.exp_mul == doctest::Approx(std::pow(kWhelpRewardBase, 5.0)));
    CHECK(EvalDragonTrialProfile(-6).exp_mul == doctest::Approx(kWhelpRewardFloor));
    CHECK(whelp5.pack_delta == 0);

    // Composes cleanly with ScaleEnemyStat and ScaleReward.
    CHECK(ScaleEnemyStat({1000, EnemyStatKind::Hp, 10, 10, sim::ScaleCurve::Classic, 16}) > 24000);
    CHECK(ScaleReward({100, RewardKind::Exp, 10, 10, 4, 0, 0u, sim::ScaleCurve::Classic, 4}) > 190);

    // Bosses scale strictly harder than regular enemies across stats, abilities, DragonTrial, and rewards.
    CHECK(EnemyStatExponent(EnemyStatKind::Hp, true) == doctest::Approx(kBossHpExponent));
    CHECK(ScaleEnemyStat({1000, EnemyStatKind::Hp, 10, 20, sim::ScaleCurve::Classic, 8, true}) >
          ScaleEnemyStat({1000, EnemyStatKind::Hp, 10, 20, sim::ScaleCurve::Classic, 8, false}));
    CHECK(EnemyStatExponent(EnemyStatKind::Ap, true) == doctest::Approx(kBossApExponent));
    CHECK(kBossHpExponent > kEnemyHpExponent);
    CHECK(kBossApExponent > kEnemyApExponent);
    CHECK(kBossCoreStatExponent > kEnemyCoreStatExponent);
    CHECK(kBossAgiExponent > kEnemyAgiExponent);
    CHECK(kBossAbilityExponent > kEnemyAbilityExponent);
    CHECK(EvalSpellCritChancePct({.base_pct = 0}) == 0);
    CHECK(EvalSpellCritChancePct({.base_pct = 100}) == 100);
    CHECK(EvalSpellCritChancePct({.base_pct = 10, .caster_int = 100, .target_int = 20, .is_party = true}) >
          EvalSpellCritChancePct({.base_pct = 10, .caster_int = 20, .target_int = 100, .is_party = false}));
    CHECK(EvalSpellCritChancePct({.base_pct = 70, .caster_int = 500, .target_int = 1, .is_party = true}) ==
          kSpellCritMaxNonGuaranteedPct);
    CHECK(ApplySpellCritDamage(100) == 150);
    CHECK(ApplySpellCritDamage(100, 120) == 120);
    CHECK(ScaleEnemyStat({100, EnemyStatKind::Power, 10, 20, sim::ScaleCurve::Classic, 8, true}) >
          ScaleEnemyStat({100, EnemyStatKind::Power, 10, 20, sim::ScaleCurve::Classic, 8, false}));
    CHECK(ScaleAbilityDamage({200,
                              EnemyAbilityKind::Magic,
                              10,
                              20,
                              {},
                              {},
                              StatKind::Intelligence,
                              StatKind::Intelligence,
                              0,
                              0,
                              0,
                              false,
                              false,
                              sim::ScaleCurve::Classic,
                              8,
                              true}) > ScaleAbilityDamage({200,
                                                           EnemyAbilityKind::Magic,
                                                           10,
                                                           20,
                                                           {},
                                                           {},
                                                           StatKind::Intelligence,
                                                           StatKind::Intelligence,
                                                           0,
                                                           0,
                                                           0,
                                                           false,
                                                           false,
                                                           sim::ScaleCurve::Classic,
                                                           8,
                                                           false}));
    CHECK(ScaleReward({100, RewardKind::Exp, 10, 20, 4, 0, 0u, sim::ScaleCurve::Classic, 0, true}) >
          ScaleReward({100, RewardKind::Exp, 10, 20, 4, 0, 0u, sim::ScaleCurve::Classic, 0, false}));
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

    // Off and Defeat leave state untouched.
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Full, BattleOutcome::Defeat) == 0u);
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Off, BattleOutcome::Victory) == 0u);
    CHECK(reg.get<PartyCondition>(ko_active).fatigue == 5);

    // Cleanse clears all negative bits + fatigue + refreshes max_hp on KO'd active and benched members.
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Cleanse, BattleOutcome::Victory) == 2u);
    CHECK((reg.get<PartyCondition>(ko_active).status_mask & kAllNegativeStatusMask) == 0u);
    CHECK((reg.get<PartyCondition>(ko_active).status_mask & kStatusKo) != 0u);
    CHECK(reg.get<Vitals>(ko_active).hp == 0);
    CHECK(reg.get<ResolvedAttributes>(ko_active).max_hp == 1000);
    CHECK((reg.get<PartyCondition>(benched).status_mask & kStatusLowHp) == 0u);

    // Revive brings KO'd member to 1 HP and restores willpower.
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Revive, BattleOutcome::ReturnToArea) == 2u);
    CHECK(reg.get<Vitals>(ko_active).hp == 1);
    CHECK((reg.get<PartyCondition>(ko_active).status_mask & kStatusKo) == 0u);
    CHECK(reg.get<PartyCondition>(ko_active).willpower == 100);

    // Full restores HP/AP/willpower and clears status_mask completely.
    CHECK(ApplyPostBattleRecovery(reg, roster, RecoveryMode::Full, BattleOutcome::Victory) == 2u);
    CHECK(reg.get<Vitals>(ko_active).hp == 1000);
    CHECK(reg.get<Vitals>(benched).ap == 200);
    CHECK(reg.get<PartyCondition>(ko_active).status_mask == kStatusNone);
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
    // Agile defender reduces crit/adventure opposed rate; tougher encounter boosts drop rate.
    CHECK(ScaleAdventureRate({100, AdventureRateKind::DropRate, 100, 100, 400, 0, 0u}) <
          ScaleAdventureRate({100, AdventureRateKind::DropRate, 100, 400, 100, 0, 0u}));
    CHECK(ScaleAdventureRate({100, AdventureRateKind::DropRate, 100, 0, 0, 20, 4u}) == 160);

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
