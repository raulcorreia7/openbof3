#include <bof3/systems/battle/battle_damage.hpp>
#include <bof3/assets/schema/types.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("BattleDamage scale applies base clamp, multipliers, elements and resistance rounding") {
    constexpr std::array<bof3::i32, 8> kMultipliers{218, 230, 243, 256, 269, 282, 294, 307};
    // Retail zero damage: value = (0x100 >> 8) clamped to 0xCD, multiplier 256.
    CHECK(BattleScaleDamage({0, 256, 0, 0, 0}) == 0);
    CHECK(BattleScaleDamage({100, 256, 0, 0, 0}) == 80);
    CHECK(BattleScaleDamage({100, kMultipliers[0], 0, 0, 0}) == 68);
    CHECK(BattleScaleDamage({100, kMultipliers[7], 0, 0, 0}) == 96);
    CHECK(BattleScaleDamage({100, 256, kBattleElementFire, 150, 0}) == 120);
    CHECK(BattleScaleDamage({100, 256, kBattleElementHoly, 0, 300}) == 240);
    CHECK(BattleScaleDamage({100, 256, kBattleElementFire | kBattleElementHoly, 150, 300}) == 360);
    // Rounding branch adds 256 when the low byte is >= 0x80.
    CHECK(BattleScaleDamage({3, 256, 0, 0, 0}) == 2);
    CHECK(BattleScaleDamage({1, 307, 0, 0, 0}) == 1);
}

TEST_CASE("BattleDamage base and enemy-to-party rolls preserve clamp and band divisors") {
    CHECK(BattleBaseDamage({50, 20, false, 0}) == 30);
    CHECK(BattleBaseDamage({50, 20, false, 1}) == 31);
    CHECK(BattleBaseDamage({10, 20, false, 1}) == 1);
    CHECK(BattleBaseDamage({10, 20, true, 1}) == 11);

    constexpr std::array<bof3::u8, 12> kDivisors{10, 11, 12, 13, 14, 15, 16, 18, 20, 0, 0, 0};
    // Enemy level 10: 10 * ((style + 2) << 8) / 10 = 256 * (style + 2) -> 10 * (style+2).
    CHECK(BattlePartyBaseDamage({100, 40, 30, false, 10, kDivisors, 0, 0}) == 72);
    CHECK(BattlePartyBaseDamage({100, 40, 30, false, 10, kDivisors, 1, 1}) == 74);
    CHECK(BattlePartyBaseDamage({100, 40, 30, true, 10, kDivisors, 0, 1}) == 103);
    CHECK(BattleDamage{}.party_base_damage({}) == 0);
    CHECK(BattlePartyBaseDamage({100, 40, 30, false, 10, {}, 0, 0}) == 72);
    CHECK(BattlePartyBaseDamage({100, 40, 30, false, 10, std::span{kDivisors}.last(1), 0, 0}) == 72);
    // High 16 bits of Battle_CalcPartyDefense are masked away.
    CHECK(BattlePartyBaseDamage({100, 40, 0x1001E, false, 10, kDivisors, 0, 0}) == 72);
}

TEST_CASE("BattleDamage hit checks retain asymmetric equality and evade rolls") {
    for (bof3::i32 threshold = 0; threshold <= 100; ++threshold) {
        for (bof3::i32 roll = 0; roll < 100; ++roll) {
            CHECK(BattlePartyHitLands({threshold, roll}) == (threshold < roll));
            CHECK(BattleEnemyHitLands({threshold, roll}) == (roll < threshold));
        }
    }
    CHECK_FALSE(BattleEvadeRoll(0));
    CHECK(BattleEvadeRoll(2));
}

TEST_CASE("BattleDamage statuses, family, spread, critical, reductions and immunity") {
    using Input = BattleFamilyDamageInput;
    CHECK(BattleFamilyDamage(Input{10, true, false, false, false}) == 10);
    CHECK(BattleFamilyDamage(Input{10, true, true, false, true}) == 20);
    CHECK(BattleFamilyDamage(Input{10, true, true, true, true}) == 40);

    CHECK(BattleStatusBlocksHit(kBattleStatusBlind) == false);
    CHECK(BattleStatusBlocksHit(kBattleStatusParalyzed));
    CHECK(BattleStatusBlockedDamage({0, kBattleStatusParalyzed}) == 1);
    CHECK(BattleStatusBlockedDamage({0, kBattleStatusBlind}) == 0);
    CHECK(BattleStatusMinimumDamage({0, kBattleStatusParalyzed}) == 0);
    CHECK(BattleStatusMinimumDamage({0, kBattleStatusSleeping}) == 1);
    CHECK(BattleStatusMinimumDamage({5, kBattleStatusSleeping}) == 5);

    CHECK(BattleSpreadDamage({100, 50}) == 50);
    CHECK(BattleSpreadDamage({3, 70}) == 2);
    CHECK(BattleCriticalDamage({40, 5}) == 85);
    CHECK(BattleFormationDamage(100) == 75);
    CHECK(BattleFormationDamage(3) == 3);
    CHECK(BattlePoisonReduction(100) == 75);
    CHECK(BattleImmuneDamage({100, false}) == 100);
    CHECK(BattleImmuneDamage({100, true}) == 0);
    CHECK(BattleCriticalMinimumDamage({0, true}) == 1);
    CHECK(BattleCriticalMinimumDamage({0, false}) == 0);
    CHECK(BattleCriticalMinimumDamage({4, true}) == 4);
}

TEST_CASE("BattleDamage policy is replaceable and validates callbacks") {
    BattleDamage rules{};
    REQUIRE(rules.Valid());
    rules.scale_damage = [](const BattleScaleDamageInput&) noexcept { return 7; };
    CHECK(rules.Valid());
    CHECK(rules.scale_damage({}) == 7);
    rules.spread_damage = nullptr;
    CHECK_FALSE(rules.Valid());
}

} // namespace
