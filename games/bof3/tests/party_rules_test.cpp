// Consolidated party domain rule tests: character stats, progression caps, and personal actions.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/party/personal_actions.hpp>
#include <bof3/systems/party/progression_rules.hpp>

#include <doctest/doctest.h>
#include <limits>

namespace {

using namespace bof3;

// --- Character stats & saturating arithmetic ---

TEST_CASE("CharacterStats defaults, StatCaps normalization, and Classic ceilings") {
    const CharacterStats wide{
        .hp = 5000,
        .ap = 5000,
        .strength = 5000,
        .defense = 5000,
        .agility = 5000,
        .intelligence = 5000,
        .level = 500,
        .experience = 1'000'000,
    };
    CHECK(CharacterStats{}.Valid());
    const auto preserved = StatCaps{}.Apply(wide);
    CHECK(preserved.hp == 5000);
    CHECK(preserved.level == 500);
    CHECK(preserved.experience == 1'000'000);

    const StatCaps classic{.hp = 999, .strength = 999, .level = 99};
    REQUIRE(classic.Valid());
    const auto capped = classic.Apply(wide);
    CHECK(capped.hp == 999);
    CHECK(capped.strength == 999);
    CHECK(capped.level == 99);
    CHECK(capped.ap == 5000);
    CHECK(capped.defense == 5000);

    CHECK_FALSE(StatCaps{.hp = -1}.Valid());
    CHECK_FALSE(StatCaps{.experience = -1}.Valid());

    const StatCaps caps{.hp = 40,
                        .ap = 20,
                        .strength = 30,
                        .defense = 25,
                        .agility = 15,
                        .intelligence = 10,
                        .level = 5,
                        .experience = 200};
    const auto norm = caps.Apply(CharacterStats{.hp = -5,
                                                .ap = 100,
                                                .strength = 30,
                                                .defense = 26,
                                                .agility = 0,
                                                .intelligence = -1,
                                                .level = 0,
                                                .experience = 500});
    CHECK(norm.Valid());
    CHECK(norm.hp == 0);
    CHECK(norm.ap == 20);
    CHECK(norm.defense == 25);
    CHECK(norm.intelligence == 0);
    CHECK(norm.level == 1);
    CHECK(norm.experience == 200);
}

TEST_CASE("Saturating arithmetic covers overflow boundaries") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    constexpr auto kMin = std::numeric_limits<i64>::min();
    static_assert(SaturatingAdd(kMax, 1) == kMax);
    static_assert(SaturatingAdd(kMin, -1) == kMin);
    static_assert(SaturatingMul(kMax, 2) == kMax);
    static_assert(SaturatingMul(kMin, -1) == kMax);

    CHECK(SaturatingAdd(kMax, kMax) == kMax);
    CHECK(SaturatingAdd(kMin, kMin) == kMin);
    CHECK(SaturatingAdd(kMax, kMin) == -1);
    CHECK(SaturatingMul(kMax, -1) == -kMax);
    CHECK(SaturatingMul(-2, kMin) == kMax);
    CHECK(SaturatingMul(kMin, kMin) == kMax);
    CHECK(SaturatingMul(0, kMin) == 0);
    CHECK(SaturatingMul(-3, -7) == 21);
    CHECK(SaturatingMul(-3, 7) == -21);
}

TEST_CASE("Experience, stat gains, and atomic LevelUp enforce caps and reject invalid updates") {
    constexpr auto kMax = std::numeric_limits<i64>::max();
    CharacterStats stats{
        .hp = 100, .ap = 20, .strength = 10, .defense = 8, .agility = 12, .intelligence = 14, .level = 1};

    CHECK(AddExperience(stats, -10) == 0);
    CHECK(AddExperience(stats, 150) == 150);
    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 50);
    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 0);

    CharacterStats near_limit{.experience = kMax - 5};
    CHECK(AddExperience(near_limit, 100) == 5);
    CHECK(near_limit.experience == kMax);

    const StatCaps caps{.hp = 150, .ap = 30, .strength = 15, .defense = 20, .agility = 12, .intelligence = 14};
    const auto applied = ApplyGain(
        stats, StatGain{.hp = 100, .ap = 5, .strength = 5, .defense = 50, .agility = 1, .intelligence = 1}, caps);
    CHECK(applied.hp == 50);
    CHECK(applied.defense == 12);
    CHECK(applied.agility == 0);
    CHECK(stats.hp == 150);
    CHECK(stats.defense == 20);

    CharacterStats near_max{.hp = kMax - 2};
    CHECK(ApplyGain(near_max, StatGain{.hp = 10}).hp == 2);
    CHECK(near_max.hp == kMax);
    CHECK(ApplyGain(near_max, StatGain{.hp = -1}).hp == 0);
    CHECK(near_max.hp == kMax);

    CharacterStats lv{.hp = 40, .ap = 8, .strength = 5, .defense = 4, .agility = 6, .intelligence = 3};
    const StatGain gain{.hp = 7, .ap = 2, .strength = 1, .defense = 2, .agility = 1, .intelligence = 2};
    CHECK(LevelUp(lv, gain));
    CHECK(lv.level == 2);
    CHECK(lv.hp == 47);
    CHECK_FALSE(LevelUp(lv, gain, StatCaps{.level = 2}));
    CHECK(lv.level == 2);
    CHECK(lv.hp == 47);
    CHECK_FALSE(LevelUp(lv, StatGain{.strength = -1}));
    CharacterStats max_lv{.level = kMax};
    CHECK_FALSE(LevelUp(max_lv, gain));
}

// --- Progression caps ---

TEST_CASE("Progression inherits caps, widens on opt-in, and preserves signed/scaled boundaries") {
    const Progression vanilla{};
    CHECK(vanilla.Valid());
    CHECK(vanilla.HpCap(999) == 999);

    const Progression widened{.hp_limit = 0, .ap_limit = 0, .stat_limit = 0};
    CHECK(widened.Valid());
    CHECK(widened.HpCap(999) == 65535);
    CHECK(Progression{.hp_limit = 5000, .ap_limit = 4000, .stat_limit = 3000}.StatCap(999) == 3000);
    CHECK_FALSE(Progression{.hp_limit = 65536}.Valid());
    CHECK(Progression{.stat_limit = 65535}.Valid());

    u16 value = 998;
    CHECK(vanilla.AddCappedStat(value, 500, 999) == 1);
    CHECK(value == 999);
    CHECK(vanilla.AddCappedStat(value, 1, 999) == 0);
    value = 60000;
    CHECK(widened.AddCappedStat(value, 10000, 999) == 1);
    CHECK(value == 65535);
    value = 100;
    CHECK(widened.AddCappedStat(value, -200, 999) == 1);
    CHECK(value == 0);

    value = 998;
    CHECK(vanilla.AddStat(value, 2, 999) == 1);
    CHECK(value == 999);
    value = 5;
    CHECK(vanilla.AddStat(value, -10, 999) == -5);
    CHECK(value == 0);
    value = 60000;
    CHECK(widened.AddStat(value, 10000, 999) == 5535);
    CHECK(value == 65535);

    CHECK(vanilla.GainHp(900, 200, 999) == 999);
    CHECK(vanilla.GainStat(5000, 0, 999) == 999);
    CHECK(widened.GainStat(5000, 100, 999) == 5100);
    CHECK(vanilla.ScaleStat(600, 200, 999) == 999);
    CHECK(vanilla.ScaleStat(-5, 100, 999) == 0);
    CHECK(widened.ScaleStat(600, 200, 999) == 1200);
    CHECK(widened.ScaleStat(40000, 200, 999) == 65535);
    CHECK(vanilla.ClampStat(1200, 999) == 999);
    CHECK(widened.ClampStat(70000u, 999) == 65535);
}

// --- Personal actions ---

TEST_CASE("PersonalActionRules route profiles, turns, action specs, and kick classifiers") {
    const auto nina_child = PersonalActionRules::RouteProfile(CharacterForm::NinaChild);
    CHECK(nina_child.kind == FieldTurnKind::Turn);
    CHECK(nina_child.facing_back == PersonalActionRules::kFacingUp);
    CHECK(nina_child.facing_away == PersonalActionRules::kFacingLeft);
    CHECK(nina_child.finish == FieldTurnFinish::EndRoute);
    CHECK(PersonalActionRules::RouteProfile(CharacterForm::Peco).finish == FieldTurnFinish::LoopAnimation);

    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuAdult, 3, PersonalActionRules::kScenarioMyriaStation,
                                              false, 3, false)
              .clear_mode);
    const auto solo_right = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, true, 1, false);
    CHECK(solo_right.target_facing == PersonalActionRules::kFacingRight);
    CHECK(solo_right.arrival_script == 0x50);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, false).arrival_script == 0x52);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, true).arrival_script == 0x40);
    CHECK(PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, false, 1, false).arrival_script == 0x41);

    const auto begin50 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 3, 3, 2, 1, 0x50);
    CHECK(begin50.action == PersonalActionRules::TurnAction::BeginScript);
    CHECK(begin50.begin_code == 2);
    const auto select52 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 5, 5, 2, 1, 0x52);
    CHECK(select52.action == PersonalActionRules::TurnAction::SelectScript);
    const auto rot = PersonalActionRules::AdvanceRouteTurn(CharacterForm::Garr, 0, 3, 1, -1, 0);
    CHECK(rot.action == PersonalActionRules::TurnAction::Rotate);
    CHECK(rot.direction == 7);

    CHECK(PersonalActionRules::ActionProfile(CharacterForm::RyuChild).cue_scale == 10);
    CHECK(PersonalActionRules::ActionProfile(CharacterForm::RyuAdult).adult_height_check);
    const auto teepo = PersonalActionRules::ActionProfile(CharacterForm::Teepo);
    CHECK(teepo.kind == PersonalActionKind::PersonalKick);
    CHECK(teepo.windup_ticks == 8);
    CHECK_FALSE(teepo.has_cue);
    const auto peco = PersonalActionRules::ActionProfile(CharacterForm::Peco);
    CHECK(peco.windup_ticks == 11);
    CHECK(peco.has_clearance_check);

    for (i32 cell = 0; cell < 256; ++cell) {
        const auto kind = PersonalActionRules::ClassifyKickCell(cell);
        const bool is_debris = cell == 0xF0 || cell == 0xF1 || cell == 0xF4;
        const bool is_tree = cell == 0xF6 || cell == 0xF7;
        auto expected_kind = PersonalActionRules::KickCellKind::None;
        if (is_debris) {
            expected_kind = PersonalActionRules::KickCellKind::Debris;
        } else if (is_tree) {
            expected_kind = PersonalActionRules::KickCellKind::BerryTree;
        }
        CHECK(kind == expected_kind);
        CHECK(PersonalActionRules::CellBlocksKick(cell) == (is_debris || is_tree));
    }
    for (u32 roll = 0; roll < 16; ++roll) {
        auto expected = PersonalActionRules::BerryOutcome::Caterpillar;
        if (roll < 7) {
            expected = PersonalActionRules::BerryOutcome::Berries;
        } else if (roll < 12) {
            expected = PersonalActionRules::BerryOutcome::Empty;
        }
        CHECK(PersonalActionRules::KickBerryOutcome(roll) == expected);
    }
    CHECK_FALSE(PersonalActionRules::KickDebrisBonus(5));
    CHECK(PersonalActionRules::KickDebrisBonus(6));
    CHECK(PersonalActionRules::MakeSpawnParams(false).z_offset == 0x100);
    CHECK(PersonalActionRules::MakeSpawnParams(true).link == 1);
}

} // namespace
