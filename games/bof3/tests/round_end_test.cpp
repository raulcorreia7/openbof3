#include <bof3/round_end.hpp>

#include <array>
#include <cstdint>
#include <doctest/doctest.h>

namespace {

using namespace bof3;

RoundEnd::PartyTurnInput party_input(std::uint16_t max_hp = 100u) {
    RoundEnd::PartyTurnInput in{};
    in.character_id = 1u;
    in.max_hp = max_hp;
    return in;
}

RoundEnd::TurnDamage reference_party_turn(const RoundEnd::PartyTurnInput& in) {
    std::int64_t hp_change = 0;

    if (in.formation == 5u) hp_change -= 1;
    if (in.character_id == 6u) hp_change -= (in.max_hp + 10) / 20;
    if (in.character_id == 0u || in.character_id == 7u) {
        if (in.dragon_form && in.battle_dragon_form == 0x12u) hp_change -= (in.max_hp + 10) / 20;
    }
    if (in.weapon == 82u) {
        const std::int64_t delta = hp_change + (in.max_hp + 10) / 20;
        hp_change = delta;
        if (delta >= in.hp) hp_change = in.hp - 1;
    }
    if (in.armor == 31u) hp_change -= 1;
    if (in.accessory_first == 22u) hp_change -= 1;
    if (in.accessory_second == 22u) hp_change -= 1;
    if (in.accessory_first == 23u) hp_change -= 1;
    if (in.accessory_second == 23u) hp_change -= 1;
    if ((in.status & 1u) != 0u) hp_change -= in.max_hp >> 1;
    return {hp_change, 0};
}

RoundEnd::TurnDamage reference_enemy_turn(const RoundEnd::EnemyTurnInput& in) {
    const std::int64_t hp_change =
        (in.status & 1u) != 0u ? static_cast<std::int16_t>(-static_cast<std::int32_t>(in.max_hp >> 1)) : 0;
    return {hp_change, 0};
}

TEST_CASE("RoundEnd defaults expose pinned status, flag and follow-up data") {
    RoundEnd rules{};
    REQUIRE(rules.valid());

    CHECK(RoundEnd::kStatusUnknown0 == 0x0001u);
    CHECK(RoundEnd::kStatusConfused == 0x0020u);
    CHECK(RoundEnd::kStatusSleeping == 0x0040u);
    CHECK(RoundEnd::kStatusPoisoned == 0x0080u);
    CHECK(RoundEnd::kHitHp == 0x01u);
    CHECK(RoundEnd::kHitAp == 0x02u);
    CHECK(RoundEnd::kHitHpLanded == 0x10u);
    CHECK(RoundEnd::kHitApLanded == 0x20u);
    CHECK(RoundEnd::kFollowUpMode == 6u);
    CHECK(RoundEnd::kFollowUpStep == 5u);
    CHECK(RoundEnd::kFormationPenalty == 5u);
    CHECK(RoundEnd::kCharacterRyuYoung == 0u);
    CHECK(RoundEnd::kCharacterPeco == 6u);
    CHECK(RoundEnd::kCharacterRyuAdult == 7u);
    CHECK(RoundEnd::kBattleDragonFormDrain == 0x12u);
    CHECK(RoundEnd::kWeaponBeastSpear == 82u);
    CHECK(RoundEnd::kArmorLifeArmor == 31u);
    CHECK(RoundEnd::kAccessoryCupidsLyre == 22u);
    CHECK(RoundEnd::kAccessoryIvoryCharm == 23u);

    const auto poison = rules.poison_followup();
    CHECK(poison.mode == 6u);
    CHECK(poison.step == 5u);
    CHECK(poison.pick == 0u);
    CHECK(poison.sub_step == 0u);
    CHECK(poison.target_flags == (RoundEnd::kHitHp | RoundEnd::kHitHpLanded));
    CHECK(poison.target_flags == 17u);
}

TEST_CASE("RoundEnd status eligibility and recovery are shared by party and enemy paths") {
    RoundEnd rules{};
    const std::uint16_t masks[] = {RoundEnd::kStatusSleeping, RoundEnd::kStatusConfused, RoundEnd::kStatusPoisoned};

    for (const std::uint16_t mask : masks) {
        CHECK_FALSE(rules.status_applies(false, mask, mask));
        CHECK_FALSE(rules.status_applies(true, 0u, mask));
        CHECK_FALSE(rules.status_applies(true, static_cast<std::uint16_t>(~mask), mask));
        CHECK(rules.status_applies(true, mask, mask));
        CHECK(rules.status_applies(true, static_cast<std::uint16_t>(mask | 1u), mask));
    }

    for (unsigned status = 0u; status <= 0xFFFFu; ++status) {
        const auto value = static_cast<std::uint16_t>(status);
        CHECK(rules.status_applies(true, value, RoundEnd::kStatusSleeping) == ((value & 0x0040u) != 0u));
        CHECK(rules.status_applies(true, value, RoundEnd::kStatusConfused) == ((value & 0x0020u) != 0u));
        CHECK(rules.status_applies(true, value, RoundEnd::kStatusPoisoned) == ((value & 0x0080u) != 0u));
    }

    const auto recovered = rules.recover_status(0xFFFFu, 7u, RoundEnd::kStatusPoisoned, true);
    CHECK(recovered.status == static_cast<std::uint16_t>(~RoundEnd::kStatusPoisoned));
    CHECK(recovered.counter == 0u);
    CHECK(recovered.recovered);

    const auto pending = rules.recover_status(0xFFFFu, 7u, RoundEnd::kStatusPoisoned, false);
    CHECK(pending.status == 0xFFFFu);
    CHECK(pending.counter == 8u);
    CHECK_FALSE(pending.recovered);

    const auto wrapped = rules.recover_status(0x0001u, 0xFFu, RoundEnd::kStatusSleeping, false);
    CHECK(wrapped.status == 0x0001u);
    CHECK(wrapped.counter == 0u);
    CHECK_FALSE(wrapped.recovered);

    const auto cleared = rules.recover_status(
        static_cast<std::uint16_t>(RoundEnd::kStatusSleeping | RoundEnd::kStatusConfused | 0x8001u), 3u,
        static_cast<std::uint16_t>(RoundEnd::kStatusSleeping | RoundEnd::kStatusConfused), true);
    CHECK(cleared.status == 0x8001u);
    CHECK(cleared.counter == 0u);
    CHECK(cleared.recovered);

    const auto single = rules.recovery_message(1u, 0x26u, 0x25u);
    CHECK(single.single);
    CHECK(single.event_id == 0x25u);
    const auto multiple = rules.recovery_message(2u, 0x26u, 0x25u);
    CHECK_FALSE(multiple.single);
    CHECK(multiple.event_id == 0x26u);
    const auto worst = rules.recovery_message(255u, 0x2Au, 0x28u);
    CHECK_FALSE(worst.single);
    CHECK(worst.event_id == 0x2Au);
}

TEST_CASE("RoundEnd party turn damage matches pinned drain, gear and status rules") {
    RoundEnd rules{};

    CHECK(rules.party_turn(party_input()) == RoundEnd::TurnDamage{0, 0});

    auto formation = party_input();
    formation.formation = 5u;
    CHECK(rules.party_turn(formation) == RoundEnd::TurnDamage{-1, 0});
    formation.formation = 4u;
    CHECK(rules.party_turn(formation) == RoundEnd::TurnDamage{0, 0});

    auto peco = party_input(9u);
    peco.character_id = 6u;
    CHECK(rules.party_turn(peco) == RoundEnd::TurnDamage{0, 0});
    peco.max_hp = 10u;
    CHECK(rules.party_turn(peco) == RoundEnd::TurnDamage{-1, 0});
    peco.max_hp = 29u;
    CHECK(rules.party_turn(peco) == RoundEnd::TurnDamage{-1, 0});
    peco.max_hp = 30u;
    CHECK(rules.party_turn(peco) == RoundEnd::TurnDamage{-2, 0});
    peco.max_hp = 100u;
    CHECK(rules.party_turn(peco) == RoundEnd::TurnDamage{-5, 0});
    peco.max_hp = 65535u;
    CHECK(rules.party_turn(peco) == RoundEnd::TurnDamage{-3277, 0});

    for (const std::uint8_t ryu : std::array<std::uint8_t, 2>{0u, 7u}) {
        auto dragon = party_input(100u);
        dragon.character_id = ryu;
        dragon.dragon_form = true;
        dragon.battle_dragon_form = 0x12u;
        CHECK(rules.party_turn(dragon) == RoundEnd::TurnDamage{-5, 0});
        dragon.battle_dragon_form = 0x11u;
        CHECK(rules.party_turn(dragon) == RoundEnd::TurnDamage{0, 0});
        dragon.battle_dragon_form = 0x12u;
        dragon.dragon_form = false;
        CHECK(rules.party_turn(dragon) == RoundEnd::TurnDamage{0, 0});
        dragon.dragon_form = true;
        dragon.character_id = 8u;
        CHECK(rules.party_turn(dragon) == RoundEnd::TurnDamage{0, 0});
    }

    auto spear = party_input(100u);
    spear.weapon = 82u;
    spear.hp = 100u;
    CHECK(rules.party_turn(spear) == RoundEnd::TurnDamage{5, 0});
    spear.hp = 5u;
    CHECK(rules.party_turn(spear) == RoundEnd::TurnDamage{4, 0});
    spear.hp = 4u;
    CHECK(rules.party_turn(spear) == RoundEnd::TurnDamage{3, 0});
    spear.hp = 0u;
    CHECK(rules.party_turn(spear) == RoundEnd::TurnDamage{-1, 0});

    auto spear_combo = party_input(100u);
    spear_combo.formation = 5u;
    spear_combo.character_id = 6u;
    spear_combo.weapon = 82u;
    spear_combo.hp = 1u;
    CHECK(rules.party_turn(spear_combo) == RoundEnd::TurnDamage{-1, 0});

    auto armor = party_input();
    armor.armor = 31u;
    CHECK(rules.party_turn(armor) == RoundEnd::TurnDamage{-1, 0});

    auto first_cupid = party_input();
    first_cupid.accessory_first = 22u;
    CHECK(rules.party_turn(first_cupid) == RoundEnd::TurnDamage{-1, 0});
    auto second_cupid = party_input();
    second_cupid.accessory_second = 22u;
    CHECK(rules.party_turn(second_cupid) == RoundEnd::TurnDamage{-1, 0});
    auto both_cupid = party_input();
    both_cupid.accessory_first = 22u;
    both_cupid.accessory_second = 22u;
    CHECK(rules.party_turn(both_cupid) == RoundEnd::TurnDamage{-2, 0});
    auto mixed_charms = party_input();
    mixed_charms.accessory_first = 22u;
    mixed_charms.accessory_second = 23u;
    CHECK(rules.party_turn(mixed_charms) == RoundEnd::TurnDamage{-2, 0});
    auto first_ivory = party_input();
    first_ivory.accessory_first = 23u;
    CHECK(rules.party_turn(first_ivory) == RoundEnd::TurnDamage{-1, 0});
    auto second_ivory = party_input();
    second_ivory.accessory_second = 23u;
    CHECK(rules.party_turn(second_ivory) == RoundEnd::TurnDamage{-1, 0});

    auto status = party_input(101u);
    status.status = 1u;
    CHECK(rules.party_turn(status) == RoundEnd::TurnDamage{-50, 0});
    auto status_odd = party_input(1u);
    status_odd.status = 1u;
    CHECK(rules.party_turn(status_odd) == RoundEnd::TurnDamage{0, 0});
    auto status_even = party_input(2u);
    status_even.status = 1u;
    CHECK(rules.party_turn(status_even) == RoundEnd::TurnDamage{-1, 0});
    auto other_status = party_input(100u);
    other_status.status = 0x80u;
    CHECK(rules.party_turn(other_status) == RoundEnd::TurnDamage{0, 0});

    auto stacked = party_input(100u);
    stacked.formation = 5u;
    stacked.character_id = 6u;
    stacked.armor = 31u;
    stacked.accessory_first = 22u;
    stacked.accessory_second = 22u;
    stacked.status = 1u;
    CHECK(rules.party_turn(stacked) == RoundEnd::TurnDamage{-59, 0});

    auto wrapped = party_input(65535u);
    wrapped.formation = 5u;
    wrapped.character_id = 6u;
    wrapped.status = 1u;
    const auto change = rules.party_turn(wrapped);
    CHECK(change == RoundEnd::TurnDamage{-36045, 0});
    CHECK(static_cast<std::int16_t>(change.hp_change) == 29491);
    auto wide = wrapped;
    wide.max_hp = 10000000000LL;
    CHECK(rules.party_turn(wide).hp_change == -5500000001LL);
    wide.character_id = 262;
    CHECK(rules.party_turn(wide).hp_change == -5000000001LL);
    CHECK(rules.enemy_turn({1u, INT64_MAX}).hp_change == -(INT64_MAX / 2));
    CHECK(RoundEnd::party_drain(INT64_MAX) == INT64_MAX / 20);

    for (unsigned max_hp = 0u; max_hp <= 0xFFFFu; ++max_hp) {
        auto peco_case = party_input(static_cast<std::uint16_t>(max_hp));
        peco_case.character_id = 6u;
        CHECK(rules.party_turn(peco_case) == reference_party_turn(peco_case));

        auto ryu_case = party_input(static_cast<std::uint16_t>(max_hp));
        ryu_case.character_id = 7u;
        ryu_case.dragon_form = true;
        ryu_case.battle_dragon_form = 0x12u;
        CHECK(rules.party_turn(ryu_case) == reference_party_turn(ryu_case));

        auto spear_case = party_input(static_cast<std::uint16_t>(max_hp));
        spear_case.weapon = 82u;
        spear_case.hp = static_cast<std::uint16_t>(max_hp >> 1);
        CHECK(rules.party_turn(spear_case) == reference_party_turn(spear_case));

        auto status_case = party_input(static_cast<std::uint16_t>(max_hp));
        status_case.status = 1u;
        CHECK(rules.party_turn(status_case) == reference_party_turn(status_case));
    }

    const struct {
        RoundEnd::PartyTurnInput input;
        std::int16_t expected;
    } cases[] = {
        {party_input(100u), 0},
        {[] {
             auto in = party_input(100u);
             in.formation = 5u;
             in.character_id = 6u;
             in.armor = 31u;
             in.accessory_first = 23u;
             return in;
         }(),
         -8},
        {[] {
             auto in = party_input(0u);
             in.weapon = 82u;
             in.hp = 0u;
             return in;
         }(),
         -1},
    };
    for (const auto& item : cases) CHECK(rules.party_turn(item.input).hp_change == item.expected);
}

TEST_CASE("RoundEnd enemy turn drain and follow-up flags match the native hook path") {
    RoundEnd rules{};

    CHECK(rules.enemy_turn({0u, 100u}) == RoundEnd::TurnDamage{0, 0});
    CHECK(rules.enemy_turn({1u, 100u}) == RoundEnd::TurnDamage{-50, 0});
    CHECK(rules.enemy_turn({1u, 0u}) == RoundEnd::TurnDamage{0, 0});
    CHECK(rules.enemy_turn({1u, 1u}) == RoundEnd::TurnDamage{0, 0});
    CHECK(rules.enemy_turn({1u, 2u}) == RoundEnd::TurnDamage{-1, 0});
    CHECK(rules.enemy_turn({1u, 65535u}) == RoundEnd::TurnDamage{-32767, 0});
    CHECK(rules.enemy_turn({0x80u, 100u}) == RoundEnd::TurnDamage{0, 0});
    CHECK(rules.enemy_turn({0xFFFFu, 100u}) == RoundEnd::TurnDamage{-50, 0});

    for (unsigned max_hp :
         std::array<unsigned, 11>{0u, 1u, 2u, 99u, 100u, 101u, 1000u, 32767u, 32768u, 65534u, 65535u}) {
        for (unsigned status = 0u; status <= 0xFFFFu; ++status) {
            const RoundEnd::EnemyTurnInput input{static_cast<std::uint16_t>(status),
                                                 static_cast<std::uint16_t>(max_hp)};
            CHECK(rules.enemy_turn(input) == reference_enemy_turn(input));
        }
    }

    CHECK_FALSE(rules.turn_active(0, 0));
    CHECK(rules.turn_active(1, 0));
    CHECK(rules.turn_active(-1, 0));
    CHECK(rules.turn_active(0, 1));
    CHECK(rules.turn_active(0, -1));
    CHECK(rules.turn_active(0x7FFF, 0));
    CHECK(rules.turn_active(static_cast<std::int16_t>(-32768), 0));

    const auto hp_only = rules.turn_followup(5, 0);
    CHECK(hp_only.mode == 6u);
    CHECK(hp_only.step == 5u);
    CHECK(hp_only.pick == 0u);
    CHECK(hp_only.sub_step == 0u);
    CHECK(hp_only.target_flags == 17u);

    const auto ap_only = rules.turn_followup(0, -3);
    CHECK(ap_only.target_flags == 34u);
    const auto both = rules.turn_followup(5, 2);
    CHECK(both.target_flags == 51u);
    const auto neither = rules.turn_followup(0, 0);
    CHECK(neither.target_flags == 0u);
    CHECK(neither.mode == 6u);
    CHECK(neither.step == 5u);
}

TEST_CASE("RoundEnd callbacks are independently replaceable and validate null") {
    RoundEnd custom{};
    custom.status_applies = [](bool, std::uint16_t, std::uint16_t) noexcept { return true; };
    custom.recover_status = [](std::uint16_t status, std::uint8_t counter, std::uint16_t mask,
                               bool recovered) noexcept -> RoundEnd::Recovery {
        return {static_cast<std::uint16_t>(status & mask), static_cast<std::uint8_t>(counter + 2u), recovered};
    };
    custom.recovery_message = [](unsigned count, unsigned, unsigned single) noexcept -> RoundEnd::Message {
        return {count + single, count == 1u};
    };
    custom.poison_followup = []() noexcept -> RoundEnd::FollowUp { return {1u, 2u, 3u, 4u, 5u}; };
    custom.party_turn = [](const RoundEnd::PartyTurnInput& in) noexcept -> RoundEnd::TurnDamage {
        return {static_cast<std::int16_t>(in.hp), static_cast<std::int16_t>(in.max_hp)};
    };
    custom.enemy_turn = [](const RoundEnd::EnemyTurnInput& in) noexcept -> RoundEnd::TurnDamage {
        return {static_cast<std::int16_t>(in.status), static_cast<std::int16_t>(in.max_hp)};
    };
    custom.turn_active = [](std::int64_t, std::int64_t ap_change) noexcept { return ap_change != 0; };
    custom.turn_followup = [](std::int64_t hp_change, std::int64_t ap_change) noexcept -> RoundEnd::FollowUp {
        return {static_cast<std::uint8_t>(hp_change), static_cast<std::uint8_t>(ap_change), 7u, 8u, 9u};
    };
    REQUIRE(custom.valid());

    CHECK(custom.status_applies(false, 0u, 0u));
    const auto recovery = custom.recover_status(0xFFFFu, 1u, 0x00FFu, true);
    CHECK(recovery.status == 0x00FFu);
    CHECK(recovery.counter == 3u);
    CHECK(recovery.recovered);
    const auto message = custom.recovery_message(2u, 10u, 20u);
    CHECK(message.event_id == 22u);
    CHECK_FALSE(message.single);
    const auto poison = custom.poison_followup();
    CHECK(poison.mode == 1u);
    CHECK(poison.target_flags == 5u);
    CHECK(custom.party_turn(party_input(7u)).hp_change == 0);
    CHECK(custom.enemy_turn({9u, 4u}).hp_change == 9);
    CHECK_FALSE(custom.turn_active(1, 0));
    CHECK(custom.turn_active(0, 1));
    const auto follow = custom.turn_followup(3, 4);
    CHECK(follow.mode == 3u);
    CHECK(follow.step == 4u);
    CHECK(follow.pick == 7u);
    CHECK(follow.sub_step == 8u);
    CHECK(follow.target_flags == 9u);

    RoundEnd defaults{};
    CHECK_FALSE(defaults.status_applies(false, 1u, 1u));
    CHECK(defaults.poison_followup().target_flags == 17u);

    RoundEnd missing{};
    missing.status_applies = nullptr;
    CHECK_FALSE(missing.valid());
    missing.status_applies = defaults.status_applies;
    missing.recover_status = nullptr;
    CHECK_FALSE(missing.valid());
    missing.recover_status = defaults.recover_status;
    missing.recovery_message = nullptr;
    CHECK_FALSE(missing.valid());
    missing.recovery_message = defaults.recovery_message;
    missing.poison_followup = nullptr;
    CHECK_FALSE(missing.valid());
    missing.poison_followup = defaults.poison_followup;
    missing.party_turn = nullptr;
    CHECK_FALSE(missing.valid());
    missing.party_turn = defaults.party_turn;
    missing.enemy_turn = nullptr;
    CHECK_FALSE(missing.valid());
    missing.enemy_turn = defaults.enemy_turn;
    missing.turn_active = nullptr;
    CHECK_FALSE(missing.valid());
    missing.turn_active = defaults.turn_active;
    missing.turn_followup = nullptr;
    CHECK_FALSE(missing.valid());
    missing.turn_followup = defaults.turn_followup;
    CHECK(missing.valid());
}

} // namespace
