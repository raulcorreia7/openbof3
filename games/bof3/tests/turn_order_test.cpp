#include <bof3/systems/battle/turn_order.hpp>
#include <bof3/assets/schema/types.hpp>

#include <array>
#include <doctest/doctest.h>
#include <span>

namespace {

using bof3::TurnOrder;

constexpr std::array<bof3::u8, 12> kThresholds = {
    0x10, 0x24, 0x40, 0x63, 0x63, 0x63, 0x08, 0x10, 0x20, 0x30, 0x63, 0x63,
};
constexpr std::array<bof3::u16, 6> kMultipliers = {0x0064, 0x007D, 0x0096, 0x00C8, 0x00FA, 0x0000};
constexpr std::array<std::array<bof3::i8, 16>, 4> kRolls = {{
    {4, 2, 2, 2, 0, 0, 0, 0, 0, 0, -1, -1, -1, -2, -2, -4},
    {6, 3, 3, 3, 0, 0, 0, 0, 0, 0, -2, -2, -2, -3, -3, -6},
    {8, 4, 4, 4, 0, 0, 0, 0, 0, 0, -3, -3, -3, -4, -4, -8},
    {10, 5, 5, 5, 0, 0, 0, 0, 0, 0, -4, -4, -4, -5, -5, -10},
}};

bof3::u8 ReferenceThreshold(bof3::u8 level, bof3::u32 table) {
    const bof3::usize base = static_cast<bof3::usize>(table) * 6;
    for (bof3::u32 i = 0; i < 6; ++i) {
        if (level < kThresholds[base + i]) return static_cast<bof3::u8>(i);
    }
    return 5;
}

bof3::i16 ReferencePartySpeed(bof3::u16 agility, bof3::u8 command, bof3::u8 ability, bof3::u16 multiplier) {
    bof3::i16 value = 0;
    if (command == 4) {
        if (ability == 0)
            value = 4;
        else if (ability == 1 || ability == 3)
            value = 2;
    }
    if (command == 5) value = 1;
    const auto scaled = static_cast<bof3::i16>(value * multiplier) / 100;
    return static_cast<bof3::i16>(scaled + agility);
}

TEST_CASE("TurnOrder able decisions use distinct party and enemy status masks") {
    TurnOrder policy;
    REQUIRE(policy.Valid());
    CHECK(TurnOrder::kPartyAbleBlocked == 0x4944u);
    CHECK(TurnOrder::kEnemyAbleBlocked == 0x4144u);

    for (bof3::u32 status = 0; status <= 0xFFFFu; ++status) {
        const bool party_blocked = (status & 0x4944u) != 0;
        const bool enemy_blocked = (status & 0x4144u) != 0;
        CHECK(policy.able(TurnOrder::Side::Party, true, static_cast<bof3::u16>(status)) == !party_blocked);
        CHECK(policy.able(TurnOrder::Side::Enemy, true, static_cast<bof3::u16>(status)) == !enemy_blocked);
    }
    CHECK_FALSE(policy.able(TurnOrder::Side::Party, false, 0));
    CHECK_FALSE(policy.able(TurnOrder::Side::Party, true, 1u << 2));
    CHECK_FALSE(policy.able(TurnOrder::Side::Party, true, 1u << 11));
    CHECK(policy.able(TurnOrder::Side::Enemy, true, 1u << 11));
    CHECK_FALSE(policy.able(TurnOrder::Side::Enemy, true, 1u << 14));
}

TEST_CASE("TurnOrder level thresholds match the pinned tables across every byte") {
    TurnOrder policy;
    const std::span<const bof3::u8> values = kThresholds;
    for (bof3::u32 table = 0; table < 2; ++table) {
        for (bof3::u32 level = 0; level <= 0xFFu; ++level) {
            CHECK(policy.threshold(static_cast<bof3::u8>(level), table, values) ==
                  ReferenceThreshold(static_cast<bof3::u8>(level), table));
        }
    }
    CHECK(policy.threshold(0, 1, values) == 0);
    CHECK(policy.threshold(7, 1, values) == 0);
    CHECK(policy.threshold(8, 1, values) == 1);
    CHECK(policy.threshold(47, 1, values) == 3);
    CHECK(policy.threshold(48, 1, values) == 4);
    CHECK(policy.threshold(98, 1, values) == 4);
    CHECK(policy.threshold(99, 1, values) == 5);
    CHECK(policy.threshold(35, 0, values) == 1);
    CHECK(policy.threshold(36, 0, values) == 2);
    CHECK(policy.threshold(98, 0, values) == 3);
    CHECK(policy.threshold(99, 0, values) == 5);
}

TEST_CASE("TurnOrder party and enemy speeds match pinned priority multipliers and rolls") {
    TurnOrder policy;
    for (const bof3::u16 multiplier : kMultipliers) {
        for (bof3::u32 command = 0; command < 8; ++command) {
            for (bof3::u32 ability = 0; ability < 4; ++ability) {
                const TurnOrder::PartyInput input{17, multiplier, static_cast<bof3::u8>(command),
                                                  static_cast<bof3::u8>(ability)};
                CHECK(policy.party_speed(input) ==
                      ReferencePartySpeed(input.agility, input.command_type, input.ability_type, input.multiplier));
            }
        }
    }
    CHECK(policy.party_speed({10, 0x007D, 4, 0}) == 15);
    CHECK(policy.party_speed({10, 0x007D, 4, 1}) == 12);
    CHECK(policy.party_speed({10, 0x007D, 4, 2}) == 10);
    CHECK(policy.party_speed({10, 0x0064, 5, 0}) == 11);
    CHECK(policy.party_speed({65535, 0x0064, 5, 0}) == 0);
    CHECK(policy.party_speed({10, 0x0000, 4, 0}) == 10);

    for (const auto& row : kRolls) {
        for (const bof3::i8 roll : row) {
            const auto expected = static_cast<bof3::i16>(static_cast<bof3::i32>(10) + roll);
            CHECK(policy.enemy_speed({10, roll}) == expected);
        }
    }
    CHECK(policy.enemy_speed({0, -4}) == -4);
    CHECK(policy.enemy_speed({2, -4}) == -2);
}

TEST_CASE("TurnOrder preemptive thresholds narrow the accumulator like the original") {
    TurnOrder policy;
    CHECK(policy.preemptive_thresholds(std::span<const bof3::u16>{}).average == 0);
    CHECK(policy.preemptive_thresholds(std::span<const bof3::u16>{}).maximum == 0);
    constexpr std::array<bof3::u16, 3> kValues = {10, 20, 30};
    const auto thresholds = policy.preemptive_thresholds(kValues);
    CHECK(thresholds.average == 20);
    CHECK(thresholds.maximum == 30);
    constexpr std::array<bof3::u16, 3> kZeros = {0, 0, 0};
    CHECK(policy.preemptive_thresholds(kZeros).average == 0);
    CHECK(policy.preemptive_thresholds(kZeros).maximum == 0);
    constexpr std::array<bof3::u16, 3> kWrapped = {65535, 1, 1};
    const auto wrap = policy.preemptive_thresholds(kWrapped);
    CHECK(wrap.average == 0);
    CHECK(wrap.maximum == 65535);
}

TEST_CASE("TurnOrder initiative supports wide scores and deterministic slot ties") {
    TurnOrder policy;
    policy.sort_ranks = TurnOrder::InitiativeOrder;
    constexpr bof3::i64 kFast = 1LL << 45;
    std::array<TurnOrder::Rank, 4> ranks{{{kFast, 90000}, {-kFast, 3}, {kFast, 70000}, {2, 4}}};
    policy.sort_ranks(ranks);
    CHECK(ranks[0].index == 70000);
    CHECK(ranks[1].index == 90000);
    CHECK(ranks[2].value == 2);
    CHECK(ranks[3].value == -kFast);
}

TEST_CASE("TurnOrder selection sort preserves original tie order and replacement hook") {
    TurnOrder policy;
    std::array<TurnOrder::Rank, 5> ranks = {{{10, 0}, {20, 1}, {20, 2}, {30, 3}, {5, 4}}};
    policy.sort_ranks(ranks);
    CHECK(ranks[0].value == 30);
    CHECK(ranks[0].index == 3);
    CHECK(ranks[1].value == 20);
    CHECK(ranks[1].index == 2);
    CHECK(ranks[2].value == 20);
    CHECK(ranks[2].index == 1);
    CHECK(ranks[3].value == 10);
    CHECK(ranks[3].index == 0);
    CHECK(ranks[4].value == 5);
    CHECK(ranks[4].index == 4);

    TurnOrder replaced;
    replaced.enemy_speed = [](TurnOrder::EnemyInput) noexcept -> bof3::i16 { return 7; };
    CHECK(replaced.enemy_speed({100, 4}) == 7);
}

} // namespace
