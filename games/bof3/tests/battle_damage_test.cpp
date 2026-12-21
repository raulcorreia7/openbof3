#include <bof3/battle_damage.hpp>
#include <bof3/types.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("BattleDamage scale applies base clamp, multipliers, elements and resistance rounding") {
    constexpr std::array<bof3::i32, 8> multipliers{218, 230, 243, 256, 269, 282, 294, 307};
    // Retail zero damage: value = (0x100 >> 8) clamped to 0xCD, multiplier 256.
    CHECK(battle_scale_damage({0, 256, 0, 0, 0}) == 0);
    CHECK(battle_scale_damage({100, 256, 0, 0, 0}) == 80);
    CHECK(battle_scale_damage({100, multipliers[0], 0, 0, 0}) == 68);
    CHECK(battle_scale_damage({100, multipliers[7], 0, 0, 0}) == 96);
    CHECK(battle_scale_damage({100, 256, kBattleElementFire, 150, 0}) == 120);
    CHECK(battle_scale_damage({100, 256, kBattleElementHoly, 0, 300}) == 240);
    CHECK(battle_scale_damage({100, 256, kBattleElementFire | kBattleElementHoly, 150, 300}) == 360);
    // Rounding branch adds 256 when the low byte is >= 0x80.
    CHECK(battle_scale_damage({3, 256, 0, 0, 0}) == 2);
    CHECK(battle_scale_damage({1, 307, 0, 0, 0}) == 1);
}

TEST_CASE("BattleDamage base and enemy-to-party rolls preserve clamp and band divisors") {
    CHECK(battle_base_damage({50, 20, false, 0}) == 30);
    CHECK(battle_base_damage({50, 20, false, 1}) == 31);
    CHECK(battle_base_damage({10, 20, false, 1}) == 1);
    CHECK(battle_base_damage({10, 20, true, 1}) == 11);

    constexpr std::array<bof3::u8, 12> divisors{10, 11, 12, 13, 14, 15, 16, 18, 20, 0, 0, 0};
    // Enemy level 10: 10 * ((style + 2) << 8) / 10 = 256 * (style + 2) -> 10 * (style+2).
    CHECK(battle_party_base_damage({100, 40, 30, false, 10, divisors, 0, 0}) == 72);
    CHECK(battle_party_base_damage({100, 40, 30, false, 10, divisors, 1, 1}) == 74);
    CHECK(battle_party_base_damage({100, 40, 30, true, 10, divisors, 0, 1}) == 103);
    CHECK(BattleDamage{}.party_base_damage({}) == 0);
    CHECK(battle_party_base_damage({100, 40, 30, false, 10, {}, 0, 0}) == 72);
    CHECK(battle_party_base_damage({100, 40, 30, false, 10, std::span{divisors}.last(1), 0, 0}) == 72);
    // High 16 bits of Battle_CalcPartyDefense are masked away.
    CHECK(battle_party_base_damage({100, 40, 0x1001E, false, 10, divisors, 0, 0}) == 72);
}

TEST_CASE("BattleDamage hit checks retain asymmetric equality and evade rolls") {
    for (bof3::i32 threshold = 0; threshold <= 100; ++threshold) {
        for (bof3::i32 roll = 0; roll < 100; ++roll) {
            CHECK(battle_party_hit_lands({threshold, roll}) == (threshold < roll));
            CHECK(battle_enemy_hit_lands({threshold, roll}) == (roll < threshold));
        }
    }
    CHECK_FALSE(battle_evade_roll(0));
    CHECK(battle_evade_roll(2));
}

TEST_CASE("BattleDamage statuses, family, spread, critical, reductions and immunity") {
    using Input = BattleFamilyDamageInput;
    CHECK(battle_family_damage(Input{10, true, false, false, false}) == 10);
    CHECK(battle_family_damage(Input{10, true, true, false, true}) == 20);
    CHECK(battle_family_damage(Input{10, true, true, true, true}) == 40);

    CHECK(battle_status_blocks_hit(kBattleStatusBlind) == false);
    CHECK(battle_status_blocks_hit(kBattleStatusParalyzed));
    CHECK(battle_status_blocked_damage({0, kBattleStatusParalyzed}) == 1);
    CHECK(battle_status_blocked_damage({0, kBattleStatusBlind}) == 0);
    CHECK(battle_status_minimum_damage({0, kBattleStatusParalyzed}) == 0);
    CHECK(battle_status_minimum_damage({0, kBattleStatusSleeping}) == 1);
    CHECK(battle_status_minimum_damage({5, kBattleStatusSleeping}) == 5);

    CHECK(battle_spread_damage({100, 50}) == 50);
    CHECK(battle_spread_damage({3, 70}) == 2);
    CHECK(battle_critical_damage({40, 5}) == 85);
    CHECK(battle_formation_damage(100) == 75);
    CHECK(battle_formation_damage(3) == 3);
    CHECK(battle_poison_reduction(100) == 75);
    CHECK(battle_immune_damage({100, false}) == 100);
    CHECK(battle_immune_damage({100, true}) == 0);
    CHECK(battle_critical_minimum_damage({0, true}) == 1);
    CHECK(battle_critical_minimum_damage({0, false}) == 0);
    CHECK(battle_critical_minimum_damage({4, true}) == 4);
}

TEST_CASE("BattleDamage policy is replaceable and validates callbacks") {
    BattleDamage rules{};
    REQUIRE(rules.valid());
    rules.scale_damage = [](const BattleScaleDamageInput&) noexcept { return 7; };
    CHECK(rules.valid());
    CHECK(rules.scale_damage({}) == 7);
    rules.spread_damage = nullptr;
    CHECK_FALSE(rules.valid());
}

} // namespace
