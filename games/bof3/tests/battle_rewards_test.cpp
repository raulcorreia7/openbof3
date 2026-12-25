#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/battle_rewards.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <span>

namespace {

using Policy = bof3::BattleRewards;

bof3::u64 ReferenceTopLevelEnemy(std::span<const Policy::EnemyCandidate> enemies) {
    bof3::i64 max = 0;
    for (const auto& enemy : enemies) {
        if (enemy.blocked) continue;
        max = std::max(max, enemy.level);
    }

    bof3::i64 min = std::numeric_limits<bof3::i64>::max();
    bof3::u64 result = 0u;
    for (const auto& enemy : enemies) {
        if (enemy.blocked) continue;
        if (max == enemy.level && enemy.hp <= min) {
            min = enemy.hp;
            result = enemy.slot;
        }
    }
    return result;
}

TEST_CASE("BattleRewards recipients honor block and excluded action flags") {
    const Policy policy{};
    REQUIRE(policy.Valid());
    CHECK(Policy::kActionSelectExcluded == 0x400u);

    CHECK(policy.exp_recipient({false, 0u}));
    CHECK(policy.exp_recipient({false, 0xFFFFFBFFu}));
    CHECK(policy.exp_recipient({false, (bof3::u64{1} << 40) | 0x3FFu}));
    CHECK_FALSE(policy.exp_recipient({false, Policy::kActionSelectExcluded}));
    CHECK_FALSE(policy.exp_recipient({false, Policy::kActionSelectExcluded | 1u}));
    CHECK_FALSE(policy.exp_recipient({false, (bof3::u64{1} << 40) | Policy::kActionSelectExcluded}));
    CHECK_FALSE(policy.exp_recipient({true, 0u}));
    CHECK_FALSE(policy.exp_recipient({true, 0xFFFFFBFFu}));
}

TEST_CASE("BattleRewards experience uses wide saturating additions and optional limits") {
    const Policy policy{};
    constexpr auto kMinimum = std::numeric_limits<bof3::i64>::min();
    constexpr auto kMaximum = std::numeric_limits<bof3::i64>::max();

    // Above 2^32 experience and limits stay intact in independent worlds.
    constexpr bof3::i64 kWide = bof3::i64{1} << 40;
    CHECK(policy.exp_added({bof3::i64{1} << 32, 1}) == (bof3::i64{1} << 32) + 1);
    CHECK(policy.exp_added({kWide, 5}) == kWide + 5);
    CHECK(policy.exp_fits({kWide, 5, std::nullopt}));
    CHECK(policy.exp_clamped({kWide, 5, std::nullopt}) == kWide + 5);
    CHECK(policy.exp_fits({kWide - 2, 1, kWide}));
    CHECK_FALSE(policy.exp_fits({kWide - 1, 1, kWide}));
    CHECK(policy.exp_clamped({kWide - 1, 1, kWide}) == kWide);

    // Pinned 9,999,999 ceiling still accepts up to limit - 1.
    CHECK(policy.exp_fits({9999997, 1, 9999999}));
    CHECK_FALSE(policy.exp_fits({9999998, 1, 9999999}));
    CHECK(policy.exp_clamped({9999998, 1, 9999999}) == 9999999);

    // Subtracting one from INT64_MIN would overflow; the comparison is safe.
    CHECK_FALSE(policy.exp_fits({0, 0, kMinimum}));
    CHECK_FALSE(policy.exp_fits({kMinimum, 0, kMinimum}));
    CHECK(policy.exp_fits({kMinimum, -1, std::nullopt}));
    CHECK(policy.exp_clamped({0, 0, kMinimum}) == kMinimum);
    CHECK(policy.exp_clamped({kMinimum, 0, kMinimum}) == kMinimum);

    // Signed 64-bit saturation and negative gains.
    CHECK(policy.exp_added({kMaximum - 5, 10}) == kMaximum);
    CHECK(policy.exp_added({kMaximum, 1}) == kMaximum);
    CHECK(policy.exp_added({kMinimum, -1}) == kMinimum);
    CHECK(policy.exp_clamped({kMaximum - 5, 10, kMaximum}) == kMaximum);
    CHECK(policy.exp_added({10, -5}) == 5);
    CHECK(policy.exp_fits({10, -5, 6}));
    CHECK_FALSE(policy.exp_fits({10, -5, 5}));

    // The pinned bridge casts the 64-bit sum back to u32 after wrapping.
    constexpr std::array<bof3::u32, 4> kCurrents = {0u, 1u, 0xFFFFFFFEu, 0xFFFFFFFFu};
    constexpr std::array<bof3::i32, 7> kGains = {0, 1, 2, -1, -5, -2147483647 - 1, 2147483647};
    for (const bof3::u32 current : kCurrents) {
        for (const bof3::i32 gain : kGains) {
            const auto total = policy.exp_added({static_cast<bof3::i64>(current), static_cast<bof3::i64>(gain)});
            CHECK(static_cast<bof3::u32>(total) == current + static_cast<bof3::u32>(gain));
        }
    }
}

TEST_CASE("BattleRewards character slot lookup keeps wide selectors and slots") {
    const Policy policy{};
    constexpr std::array<bof3::u64, 4> kSlots = {5u, 300u, 70000u, 7u};

    CHECK(policy.character_slot(0u, kSlots) == 5u);
    CHECK(policy.character_slot(1u, kSlots) == 300u);
    CHECK(policy.character_slot(2u, kSlots) == 70000u);
    // The provider alias for entry 7 lives in the adapter, not this policy.
    CHECK(policy.character_slot(3u, kSlots) == 7u);
    CHECK(policy.character_slot(4u, kSlots) == 0u);

    // No selector mask: selectors above 255 index the wide table directly.
    std::array<bof3::u64, 301> wide_slots{};
    wide_slots[256] = 42u;
    wide_slots[300] = (bof3::u64{1} << 40);
    CHECK(policy.character_slot(0u, wide_slots) == 0u);
    CHECK(policy.character_slot(256u, wide_slots) == 42u);
    CHECK(policy.character_slot(300u, wide_slots) == (bof3::u64{1} << 40));
    CHECK(policy.character_slot(301u, wide_slots) == 0u);
    const std::span<const bof3::u64> empty_slots;
    CHECK(policy.character_slot(0u, empty_slots) == 0u);
}

TEST_CASE("BattleRewards target wrap keeps check order and boundaries") {
    const Policy policy{};

    CHECK(policy.wrap_target({10, 3, 2}) == 10);
    CHECK(policy.wrap_target({10, 3, 11}) == 3);
    CHECK(policy.wrap_target({10, 3, 3}) == 3);
    CHECK(policy.wrap_target({10, 3, 5}) == 5);
    CHECK(policy.wrap_target({10, 3, 10}) == 10);
    CHECK(policy.wrap_target({2, 5, 3}) == 2);
    CHECK(policy.wrap_target({2, 5, 6}) == 5);
    CHECK(policy.wrap_target({-5, 0, -10}) == -5);
    CHECK(policy.wrap_target({0, -2, -1}) == -1);
    constexpr bof3::i64 kWide = bof3::i64{1} << 40;
    CHECK(policy.wrap_target({kWide + 10, kWide + 3, 2}) == kWide + 10);
    CHECK(policy.wrap_target({10, 3, kWide}) == 3);
}

TEST_CASE("BattleRewards wide top-level enemy target keeps full levels, HP and slots") {
    const Policy policy{};
    const std::span<const Policy::EnemyCandidate> none;
    CHECK(policy.pick_top_level_enemy(none) == 0u);

    // The same values are intentionally above the pinned u16/u8 field widths.
    const std::array<Policy::EnemyCandidate, 4> wide{{
        {70000, 100, 300u, false},
        {70001, 50, 400u, false},
        {70001, 50, 500u, false},
        {65535, 10, 70000u, false},
    }};
    CHECK(policy.pick_top_level_enemy(wide) == 500u);
    CHECK(policy.pick_top_level_enemy(wide) == ReferenceTopLevelEnemy(wide));

    const std::array<Policy::EnemyCandidate, 2> hp_width{{
        {5, 65536, 300u, false},
        {5, 1, 400u, false},
    }};
    CHECK(policy.pick_top_level_enemy(hp_width) == 400u);
    CHECK(policy.pick_top_level_enemy(hp_width) == ReferenceTopLevelEnemy(hp_width));

    const std::array<Policy::EnemyCandidate, 2> slot_width{{
        {9, 20, 300u, false},
        {9, 20, 70000u, false},
    }};
    CHECK(policy.pick_top_level_enemy(slot_width) == 70000u);
    CHECK(policy.pick_top_level_enemy(slot_width) == ReferenceTopLevelEnemy(slot_width));

    const std::array<Policy::EnemyCandidate, 3> blocked{{
        {90000, 1, 300u, true},
        {80000, 2, 400u, true},
        {70000, 300, 500u, true},
    }};
    CHECK(policy.pick_top_level_enemy(blocked) == 0u);

    const std::array<Policy::EnemyCandidate, 4> basic{{
        {5, 100, 3u, false},
        {7, 50, 4u, false},
        {7, 50, 5u, false},
        {6, 10, 6u, false},
    }};
    CHECK(policy.pick_top_level_enemy(basic) == 5u);
    CHECK(policy.pick_top_level_enemy(basic) == ReferenceTopLevelEnemy(basic));

    const std::array<Policy::EnemyCandidate, 3> full_hp{{
        {7, std::numeric_limits<bof3::i64>::max(), 8u, false},
        {7, std::numeric_limits<bof3::i64>::max() - 1, 9u, false},
        {7, std::numeric_limits<bof3::i64>::max(), 10u, false},
    }};
    CHECK(policy.pick_top_level_enemy(full_hp) == 9u);
    CHECK(policy.pick_top_level_enemy(full_hp) == ReferenceTopLevelEnemy(full_hp));

    for (bof3::u32 mask = 0; mask < 16u; ++mask) {
        const std::array<Policy::EnemyCandidate, 4> sample{{
            {70000 + (mask & 3u), 65536 + mask, 300u, (mask & 1u) != 0u},
            {70010, (bof3::i64{1} << 32) + mask, 400u, (mask & 2u) != 0u},
            {70000 + (mask & 1u), 20 + mask * 3u, 500u + mask, false},
            {90000 + mask, 1, 70000u + mask, (mask & 4u) != 0u},
        }};
        CHECK(policy.pick_top_level_enemy(sample) == ReferenceTopLevelEnemy(sample));
    }
}

TEST_CASE("BattleRewards policy callbacks are replaceable and validated") {
    Policy custom{};
    custom.exp_recipient = [](Policy::RecipientInput) noexcept { return true; };
    custom.exp_fits = [](Policy::ExpInput) noexcept { return true; };
    custom.exp_added = [](Policy::ExpValue) noexcept -> bof3::i64 { return 7; };
    custom.exp_clamped = [](Policy::ExpInput) noexcept -> bof3::i64 { return 9; };
    custom.character_slot = [](bof3::u64, std::span<const bof3::u64>) noexcept -> bof3::u64 { return 8u; };
    custom.wrap_target = [](Policy::TargetWrap) noexcept -> bof3::i64 { return 13; };
    custom.pick_top_level_enemy = [](std::span<const Policy::EnemyCandidate>) noexcept -> bof3::u64 { return 7u; };
    REQUIRE(custom.Valid());
    CHECK(custom.exp_recipient({true, 0u}));
    CHECK(custom.exp_fits({}));
    CHECK(custom.exp_added({}) == 7);
    CHECK(custom.exp_clamped({}) == 9);
    CHECK(custom.character_slot(0u, {}) == 8u);
    CHECK(custom.wrap_target({}) == 13);
    CHECK(custom.pick_top_level_enemy({}) == 7u);

    Policy missing{};
    missing.exp_recipient = nullptr;
    CHECK_FALSE(missing.Valid());
    missing = Policy{};
    missing.exp_fits = nullptr;
    CHECK_FALSE(missing.Valid());
    missing = Policy{};
    missing.exp_added = nullptr;
    CHECK_FALSE(missing.Valid());
    missing = Policy{};
    missing.exp_clamped = nullptr;
    CHECK_FALSE(missing.Valid());
    missing = Policy{};
    missing.character_slot = nullptr;
    CHECK_FALSE(missing.Valid());
    missing = Policy{};
    missing.wrap_target = nullptr;
    CHECK_FALSE(missing.Valid());
    missing = Policy{};
    missing.pick_top_level_enemy = nullptr;
    CHECK_FALSE(missing.Valid());
}

} // namespace
