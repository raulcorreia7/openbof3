#include <bof3/systems/party/character_stats.hpp>
#include <bof3/assets/schema/types.hpp>

#include <doctest/doctest.h>
#include <limits>

namespace {

using namespace bof3;

TEST_CASE("CharacterStats defaults are valid and uncapped") {
    const CharacterStats empty{};
    CHECK(empty.Valid());
    CHECK(empty.level == 1);
    CHECK(empty.hp == 0);
    CHECK(empty.experience == 0);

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
    const auto preserved = StatCaps{}.Apply(wide);
    CHECK(preserved.hp == wide.hp);
    CHECK(preserved.ap == wide.ap);
    CHECK(preserved.strength == wide.strength);
    CHECK(preserved.defense == wide.defense);
    CHECK(preserved.agility == wide.agility);
    CHECK(preserved.intelligence == wide.intelligence);
    CHECK(preserved.level == wide.level);
    CHECK(preserved.experience == wide.experience);

    // The Classic compatibility pack opts into HP, strength and level ceilings only.
    const StatCaps classic{.hp = 999, .strength = 999, .level = 99};
    CHECK(classic.Valid());
    const auto capped = classic.Apply(wide);
    CHECK(capped.hp == 999);
    CHECK(capped.strength == 999);
    CHECK(capped.level == 99);
    CHECK(capped.ap == 5000);
    CHECK(capped.defense == 5000);
    CHECK(capped.agility == 5000);
    CHECK(capped.intelligence == 5000);
    CHECK(capped.experience == 1'000'000);
}

TEST_CASE("StatCaps validation and normalization keep wide values nonnegative") {
    CHECK_FALSE(StatCaps{.hp = -1}.Valid());
    CHECK_FALSE(StatCaps{.experience = -1}.Valid());

    const StatCaps caps{
        .hp = 40,
        .ap = 20,
        .strength = 30,
        .defense = 25,
        .agility = 15,
        .intelligence = 10,
        .level = 5,
        .experience = 200,
    };
    CHECK(caps.Valid());

    const auto normalized = caps.Apply(CharacterStats{
        .hp = -5,
        .ap = 100,
        .strength = 30,
        .defense = 26,
        .agility = 0,
        .intelligence = -1,
        .level = 0,
        .experience = 500,
    });
    CHECK(normalized.Valid());
    CHECK(normalized.hp == 0);
    CHECK(normalized.ap == 20);
    CHECK(normalized.strength == 30);
    CHECK(normalized.defense == 25);
    CHECK(normalized.agility == 0);
    CHECK(normalized.intelligence == 0);
    CHECK(normalized.level == 1);
    CHECK(normalized.experience == 200);
}

TEST_CASE("Saturating arithmetic covers overflow boundaries") {
    constexpr auto kMaximum = std::numeric_limits<bof3::i64>::max();
    constexpr auto kMinimum = std::numeric_limits<bof3::i64>::min();
    static_assert(SaturatingAdd(kMaximum, 1) == kMaximum);
    static_assert(SaturatingAdd(kMinimum, -1) == kMinimum);
    static_assert(SaturatingMul(kMaximum, 2) == kMaximum);
    static_assert(SaturatingMul(kMinimum, -1) == kMaximum);

    CHECK(SaturatingAdd(kMaximum, kMaximum) == kMaximum);
    CHECK(SaturatingAdd(kMinimum, kMinimum) == kMinimum);
    CHECK(SaturatingAdd(kMaximum, kMinimum) == -1);
    CHECK(SaturatingAdd(-1, 1) == 0);
    CHECK(SaturatingAdd(20, 22) == 42);

    CHECK(SaturatingMul(kMaximum, -1) == -kMaximum);
    CHECK(SaturatingMul(kMinimum, 2) == kMinimum);
    CHECK(SaturatingMul(-2, kMinimum) == kMaximum);
    CHECK(SaturatingMul(kMinimum, kMinimum) == kMaximum);
    CHECK(SaturatingMul(0, kMinimum) == 0);
    CHECK(SaturatingMul(-3, -7) == 21);
    CHECK(SaturatingMul(-3, 7) == -21);
    CHECK(SaturatingMul(3, -7) == -21);
}

TEST_CASE("Experience and growth clamp independently from uncapped defaults") {
    CharacterStats stats{
        .hp = 100,
        .ap = 20,
        .strength = 10,
        .defense = 8,
        .agility = 12,
        .intelligence = 14,
        .level = 1,
        .experience = 0,
    };

    CHECK(AddExperience(stats, -10) == 0);
    CHECK(stats.experience == 0);
    CHECK(AddExperience(stats, 150) == 150);
    CHECK(stats.experience == 150);

    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 50);
    CHECK(stats.experience == 200);
    CHECK(AddExperience(stats, 100, StatCaps{.experience = 200}) == 0);
    CHECK(stats.experience == 200);

    CharacterStats near_limit{.experience = std::numeric_limits<bof3::i64>::max() - 5};
    CHECK(AddExperience(near_limit, 100) == 5);
    CHECK(near_limit.experience == std::numeric_limits<bof3::i64>::max());

    const StatCaps caps{
        .hp = 150,
        .ap = 30,
        .strength = 15,
        .defense = 20,
        .agility = 12,
        .intelligence = 14,
    };
    const StatGain gain{
        .hp = 100,
        .ap = 5,
        .strength = 5,
        .defense = 50,
        .agility = 1,
        .intelligence = 1,
    };
    const auto applied = ApplyGain(stats, gain, caps);
    CHECK(applied.hp == 50);
    CHECK(applied.ap == 5);
    CHECK(applied.strength == 5);
    CHECK(applied.defense == 12);
    CHECK(applied.agility == 0);
    CHECK(applied.intelligence == 0);
    CHECK(stats.hp == 150);
    CHECK(stats.ap == 25);
    CHECK(stats.strength == 15);
    CHECK(stats.defense == 20);
    CHECK(stats.agility == 12);
    CHECK(stats.intelligence == 14);

    CharacterStats near_max{.hp = std::numeric_limits<bof3::i64>::max() - 2};
    const auto saturated = ApplyGain(near_max, StatGain{.hp = 10});
    CHECK(saturated.hp == 2);
    CHECK(near_max.hp == std::numeric_limits<bof3::i64>::max());

    const auto before = near_max;
    const auto rejected = ApplyGain(near_max, StatGain{.hp = -1});
    CHECK(rejected.hp == 0);
    CHECK(rejected.ap == 0);
    CHECK(rejected.strength == 0);
    CHECK(rejected.defense == 0);
    CHECK(rejected.agility == 0);
    CHECK(rejected.intelligence == 0);
    CHECK(near_max.hp == before.hp);
}

TEST_CASE("Level up advances once and rejects capped or invalid updates atomically") {
    CharacterStats stats{.hp = 40, .ap = 8, .strength = 5, .defense = 4, .agility = 6, .intelligence = 3};
    const StatGain gain{.hp = 7, .ap = 2, .strength = 1, .defense = 2, .agility = 1, .intelligence = 2};

    CHECK(LevelUp(stats, gain));
    CHECK(stats.level == 2);
    CHECK(stats.hp == 47);
    CHECK(stats.ap == 10);
    CHECK(stats.strength == 6);
    CHECK(stats.defense == 6);
    CHECK(stats.agility == 7);
    CHECK(stats.intelligence == 5);

    const StatCaps level_cap{.level = 2};
    const auto snapshot = stats;
    CHECK_FALSE(LevelUp(stats, gain, level_cap));
    CHECK(stats.level == snapshot.level);
    CHECK(stats.hp == snapshot.hp);
    CHECK(stats.defense == snapshot.defense);

    CharacterStats invalid_gain_stats{.level = 1};
    CHECK_FALSE(LevelUp(invalid_gain_stats, StatGain{.strength = -1}));
    CHECK(invalid_gain_stats.level == 1);

    CharacterStats max_level{.level = std::numeric_limits<bof3::i64>::max()};
    CHECK_FALSE(LevelUp(max_level, gain));
    CHECK(max_level.level == std::numeric_limits<bof3::i64>::max());

    CharacterStats capped_growth{.hp = 10};
    const StatCaps hp_cap{.hp = 12};
    CHECK(LevelUp(capped_growth, StatGain{.hp = 10}, hp_cap));
    CHECK(capped_growth.level == 2);
    CHECK(capped_growth.hp == 12);
}

} // namespace
