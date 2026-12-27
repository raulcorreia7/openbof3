#include <bof3/systems/core/rpg_formulas.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("ExpForLevel sums intervals and rejects level 100 or higher") {
    constexpr std::array<u16, 4u> kIntervals{10u, 25u, 40u, 60u};
    CHECK(ExpForLevel(kIntervals, 0u) == 0);
    CHECK(ExpForLevel(kIntervals, 1u) == 10);
    CHECK(ExpForLevel(kIntervals, 3u) == 75);
    CHECK(ExpForLevel(kIntervals, 10u) == 135);
    CHECK(ExpForLevel(kIntervals, 99u) == 135);
    CHECK(ExpForLevel(kIntervals, 100u) == -1);
    CHECK(ExpForLevel(kIntervals, 255u) == -1);
    CHECK(ExpForLevelUnlocked(kIntervals, 4) == 135);
    CHECK(ExpForLevelUnlocked(kIntervals, 99) == 5835);
    CHECK(ExpForLevelUnlocked(kIntervals, 100) > ExpForLevelUnlocked(kIntervals, 99));
    CHECK(ExpForLevelUnlocked(kIntervals, 250) > ExpForLevelUnlocked(kIntervals, 100));
    CHECK(ExpForLevelUnlocked(kIntervals, 999) > ExpForLevelUnlocked(kIntervals, 250));
}

TEST_CASE("ApplyResistanceDelta clamps ranks and preserves immunity lock") {
    u8 rank = 2u;
    CHECK(ApplyResistanceDelta(rank, 2) == 1);
    CHECK(rank == 4u);
    CHECK(ApplyResistanceDelta(rank, 10) == 1);
    CHECK(rank == 6u);
    // Already at rank 6 or immune rank 7: positive and negative deltas are rejected.
    CHECK(ApplyResistanceDelta(rank, 1) == 0);
    CHECK(ApplyResistanceDelta(rank, -1) == 0);
    CHECK(rank == 6u);

    rank = 1u;
    CHECK(ApplyResistanceDelta(rank, -5) == 1);
    CHECK(rank == 0u);

    // Zero delta promotes to absorb/immune rank 7 and locks subsequent zero deltas.
    CHECK(ApplyResistanceDelta(rank, 0) == 1);
    CHECK(rank == 7u);
    CHECK(ApplyResistanceDelta(rank, 0) == 0);
    CHECK(ApplyResistanceDelta(rank, -2) == 0);
    CHECK(rank == 7u);
}

TEST_CASE("ApplyPercentDelta clamps overflow, signed wrap, and max saturation") {
    u8 value = 50u;
    CHECK(ApplyPercentDelta(value, 20u) == 1u);
    CHECK(value == 70u);

    // Unsigned sum >= 128 wraps negative as i8 and resets to 0.
    CHECK(ApplyPercentDelta(value, 60u) == 1u);
    CHECK(value == 0u);

    // Values in [101, 127] clamp to 100.
    value = 95u;
    CHECK(ApplyPercentDelta(value, 10u) == 1u);
    CHECK(value == 100u);

    // Already at 100: returns 0 and leaves value unchanged.
    CHECK(ApplyPercentDelta(value, 5u) == 0u);
    CHECK(value == 100u);
}

TEST_CASE("LevelUpStatDelta floors negative net gains at zero") {
    CHECK(LevelUpStatDelta(5, 2) == 7);
    CHECK(LevelUpStatDelta(3, -1) == 2);
    CHECK(LevelUpStatDelta(2, -5) == 0);
    CHECK(LevelUpStatDelta(0, 0) == 0);
}

TEST_CASE("DragonAffinityBonus maps affinity ranks with clamping") {
    CHECK(DragonAffinityBonus(-10) == -5);
    CHECK(DragonAffinityBonus(-2) == -5);
    CHECK(DragonAffinityBonus(-1) == -2);
    CHECK(DragonAffinityBonus(0) == 0);
    CHECK(DragonAffinityBonus(1) == 3);
    CHECK(DragonAffinityBonus(2) == 6);
    CHECK(DragonAffinityBonus(9) == 6);
}

TEST_CASE("ElementDamagePercent sums primary elemental resistances and handles out-of-range ranks") {
    const std::array<u8, kElementRankCount> ranks{0u, 2u, 6u, 7u, 99u, 2u, 2u, 2u, 2u};
    CHECK(ElementDamagePercent(ranks, 0u) == 0);
    CHECK(ElementDamagePercent(ranks, kElementFire) == 300);
    CHECK(ElementDamagePercent(ranks, kElementFrost | kElementEarth) == 0);
    CHECK(ElementDamagePercent(ranks, kElementElectric) == 0);
    CHECK(ElementDamagePercent(ranks, kElementEarth) == -100);
    CHECK(ElementDamagePercent(ranks, kElementWind) == 100);
    // Non-primary bits are ignored by ElementDamagePercent.
    CHECK(ElementDamagePercent(ranks, kElementHoly | kElementPsionic) == 0);
}

TEST_CASE("ElementStatusHitPercent and ElementMentalDamagePercent resolve mental bits in order") {
    const std::array<u8, kElementRankCount> ranks{2u, 2u, 2u, 2u, 2u, 2u, 1u, 3u, 7u};
    CHECK(ElementStatusHitPercent(ranks, kElementFire) == -1);
    CHECK(ElementStatusHitPercent(ranks, kElementPsionic) == 150);
    CHECK(ElementStatusHitPercent(ranks, kElementStatus) == 75);
    CHECK(ElementStatusHitPercent(ranks, kElementDeath) == 0);
    // Multiple flags resolve with Death overriding Status overriding Psionic.
    CHECK(ElementStatusHitPercent(ranks, kElementPsionic | kElementStatus) == 75);
    CHECK(ElementStatusHitPercent(ranks, kElementPsionic | kElementDeath) == 0);

    CHECK(ElementMentalDamagePercent(ranks, kElementFire) == 0);
    CHECK(ElementMentalDamagePercent(ranks, kElementPsionic) == 200);
    CHECK(ElementMentalDamagePercent(ranks, kElementStatus) == 75);
    CHECK(ElementMentalDamagePercent(ranks, kElementDeath) == -100);
    CHECK(ElementMentalDamagePercent(ranks, kElementPsionic | kElementDeath) == -100);

    const std::array<u8, kElementRankCount> invalid_ranks{9u, 9u, 9u, 9u, 9u, 9u, 9u, 9u, 9u};
    CHECK(ElementStatusHitPercent(invalid_ranks, kElementPsionic) == 100);
    CHECK(ElementMentalDamagePercent(invalid_ranks, kElementStatus) == 100);
}

TEST_CASE("HolyHitPercent checks holy mask and defaults out-of-range rank to 5") {
    std::array<u8, kElementRankCount> ranks{};
    ranks.fill(2u);
    ranks[kRankIndexHoly] = 1u;
    CHECK(HolyHitPercent(ranks, kElementFire) == 0);
    CHECK(HolyHitPercent(ranks, kElementHoly) == 200);
    ranks[kRankIndexHoly] = 0u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == -1);
    ranks[kRankIndexHoly] = 99u;
    CHECK(HolyHitPercent(ranks, kElementHoly) == 0);
}

TEST_CASE("CalculateHealAmount heals living targets and harms undead targets") {
    // Living target (holy rank 5 -> rate +100 -> negative output heals).
    CHECK(CalculateHealAmount(50u, 100u, 5u) == -100);
    // Double heal (holy rank 6 -> rate +200).
    CHECK(CalculateHealAmount(50u, 100u, 6u) == -200);
    // Neutral (holy rank 3 -> rate 0).
    CHECK(CalculateHealAmount(50u, 100u, 3u) == 0);
    // Undead reversal (holy rank 2 -> rate -100 -> positive output deals damage).
    CHECK(CalculateHealAmount(50u, 100u, 2u) == 100);
    CHECK(CalculateHealAmount(50u, 100u, 0u) == 300);
    // Out-of-range rank defaults to rank 5.
    CHECK(CalculateHealAmount(50u, 100u, 42u) == -100);
}

TEST_CASE("DragonSpriteSlot resolves splice override, exact forms, and elemental prefixes") {
    CHECK(DragonSpriteSlot("whelp", "") == kSlotWhelp);
    CHECK(DragonSpriteSlot("dragon", "") == kSlotDragon);
    CHECK(DragonSpriteSlot("pygmy", "") == kSlotPygmy);
    CHECK(DragonSpriteSlot("hybrid_6", "") == kSlotHybrid67);
    CHECK(DragonSpriteSlot("hybrid_0", "") == kSlotHybrid01);
    CHECK(DragonSpriteSlot("tiamat", "") == kSlotTiamat);
    CHECK(DragonSpriteSlot("hybrid_2", "") == kSlotHybrid23);
    CHECK(DragonSpriteSlot("behemoth", "") == kSlotBehemoth);
    CHECK(DragonSpriteSlot("warrior", "") == kSlotWarrior);
    CHECK(DragonSpriteSlot("hybrid_8", "") == kSlotHybrid89);
    CHECK(DragonSpriteSlot("kaiser_controlled", "") == kSlotKaiser);
    CHECK(DragonSpriteSlot("weretiger", "") == kSlotWeretiger);
    CHECK(DragonSpriteSlot("trygon", "") == kSlotDragonAlt);
    CHECK(DragonSpriteSlot("hybrid_9_alt", "") == kSlotHybrid89Alt);

    // Splice ID overrides base form ID.
    CHECK(DragonSpriteSlot("whelp", "frost_tiamat") == kSlotTiamatAlt);
    CHECK(DragonSpriteSlot("dragon", "kaiser_berserk") == kSlotKaiser);

    // Specific entries win before prefix fallbacks.
    CHECK(DragonSpriteSlot("frost_pygmy", "") == kSlotPygmyAlt);
    CHECK(DragonSpriteSlot("thunder_dragon", "") == kSlotDragonAlt);
    CHECK(DragonSpriteSlot("frost_custom", "") == kSlotDragonAlt);
    CHECK(DragonSpriteSlot("thunder_custom", "") == kSlotPygmyAlt);
    CHECK(DragonSpriteSlot("unknown_form", "") == kNoDragonSpriteSlot);
}

} // namespace
