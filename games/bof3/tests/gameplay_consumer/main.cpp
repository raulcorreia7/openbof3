#include <bof3/battle_party.hpp>
#include <bof3/bmagic_rules.hpp>
#include <bof3/character_stats.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/roster.hpp>
#include <bof3/video/surface.hpp>
#include <bof3/vitals.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

struct Checks {
    int failures = 0;

    void expect(bool condition, const char* message) {
        if (condition) return;
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
};

struct StridedSlot {
    std::uint8_t flags{};
    std::array<std::uint8_t, 11> padding{};
};

void test_slot_pools(Checks& check) {
    using bof3::BMagicRules;

    std::vector<StridedSlot> pool(256u);
    for (std::size_t index = 0u; index < 255u; ++index) {
        check.expect(BMagicRules::alloc_free_slot(&pool.front().flags, sizeof(StridedSlot), pool.size()) ==
                         static_cast<std::uint8_t>(index),
                     "byte API allocates slots 0..254");
    }
    pool[255].flags = 0x40u;
    check.expect(BMagicRules::alloc_free_slot(&pool.front().flags, sizeof(StridedSlot), pool.size()) ==
                     BMagicRules::kNoSlot,
                 "byte API returns kNoSlot for unrepresentable slot 255");
    check.expect(pool[255].flags == 0x40u, "byte API leaves unrepresentable slot unmutated");
    check.expect(BMagicRules::alloc_free_slot_wide(&pool.front().flags, sizeof(StridedSlot), pool.size()) == 255u,
                 "wide API allocates slot 255");
    check.expect(pool[255].flags == 0x41u, "wide API preserves unrelated flag bits");
    check.expect(BMagicRules::alloc_free_slot_wide(&pool.front().flags, sizeof(StridedSlot), pool.size()) ==
                     BMagicRules::kNoSlotWide,
                 "wide API reports exhaustion");

    std::vector<StridedSlot> large(300u);
    for (std::size_t index = 0u; index < large.size(); ++index) {
        check.expect(BMagicRules::alloc_free_slot_wide(&large.front().flags, sizeof(StridedSlot), large.size()) ==
                         index,
                     "wide API allocates arbitrary pool indices");
    }
    check.expect(BMagicRules::alloc_free_slot_wide(nullptr, sizeof(StridedSlot), large.size()) ==
                     BMagicRules::kNoSlotWide,
                 "wide API rejects null pool");
    check.expect(BMagicRules::alloc_free_slot(nullptr, sizeof(StridedSlot), large.size()) == BMagicRules::kNoSlot,
                 "byte API rejects null pool");
}

void test_expanded_rules(Checks& check) {
    using bof3::BattleParty;
    using bof3::PartyRoster;
    using bof3::Vitals;

    constexpr auto heal = Vitals::adjust({Vitals::Gauge::Health, Vitals::Action::Gain, 90000, 120000, 15000});
    static_assert(heal.applied && heal.value == 105000);
    constexpr auto large = Vitals::adjust(
        {Vitals::Gauge::Health, Vitals::Action::Gain, 1'000'000'000'000, 2'000'000'000'000, 500'000'000'000});
    static_assert(large.applied && large.value == 1'500'000'000'000);

    constexpr unsigned vacant = ~0u;
    std::array<unsigned, 8> field{};
    std::array<unsigned, 8> battle{};
    field.fill(vacant);
    battle.fill(vacant);
    const PartyRoster roster{};
    PartyRoster::Orders<unsigned> orders{field, battle, 0u, vacant};
    for (std::size_t index = 0u; index < field.size(); ++index) {
        check.expect(roster.add(orders, 100u + static_cast<unsigned>(index)) == PartyRoster::Placement::Appended,
                     "roster appends beyond four members");
        orders.active = index + 1u;
    }
    check.expect(roster.add(orders, 200u) == PartyRoster::Placement::Full,
                 "full eight-member party rejects an unflagged join");

    BattleParty party{};
    party.spacing = 2.0;
    party.begin(42u, {10.0, 20.0});
    for (unsigned index = 0u; index < 10u; ++index) {
        const auto position = party.place(300u + index, index, {1.0, 0.0}, 2u);
        check.expect(position.x == 12.0 && position.y == 20.0, "party placement expands beyond four members");
    }
    check.expect(party.members.size() == 10u, "battle party holds ten members");
    check.expect(bof3::battle_party_defense(8 * 100, 8u, 150) == 125, "party defense averages beyond four members");
    check.expect(bof3::BMagicRules::should_finish_on_zero_tick(0) &&
                     !bof3::BMagicRules::should_finish_on_zero_tick(0, 1),
                 "zero-tick completion keeps defaults");
}

} // namespace

int main() {
    Checks check;
    bof3::video::Surface screen;
    screen.clear({0, 0, 1, 1}, 255, 0, 0);
    std::array<std::uint8_t, 4> pixel{};
    check.expect(screen.render({.area = {0, 0, 1, 1}}, pixel) && pixel == decltype(pixel){255, 0, 0, 255},
                 "independent surface produces RGBA");
    bof3::CharacterStats hero{.level = 999};
    check.expect(bof3::level_up(hero, {.hp = 1000000, .strength = 200000}) && hero.level == 1000 &&
                     hero.hp == 1000000 && hero.strength == 200000,
                 "wide progression retains values");
    test_slot_pools(check);
    test_expanded_rules(check);
    if (check.failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", check.failures);
        return 1;
    }
    return 0;
}
