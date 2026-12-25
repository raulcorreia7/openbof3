#include <bof3/systems/battle/battle_party.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/party/character_stats.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/field/dialogue.hpp>
#include <bof3/systems/party/party_state.hpp>
#include <bof3/systems/party/roster.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/dialogue_menu.hpp>
#include <bof3/systems/party/vitals.hpp>

#include <array>
#include <cstdio>
#include <vector>

namespace {

struct Checks {
    bof3::i32 failures = 0;

    void expect(bool condition, const char* message) {
        if (condition) return;
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
};

struct StridedSlot {
    bof3::u8 flags{};
    std::array<bof3::u8, 11> padding{};
};

void test_slot_pools(Checks& check) {
    using bof3::BMagicRules;

    std::vector<StridedSlot> pool(256u);
    for (bof3::usize index = 0u; index < 255u; ++index) {
        check.expect(BMagicRules::AllocFreeSlot(&pool.front().flags, sizeof(StridedSlot), pool.size()) ==
                         static_cast<bof3::u8>(index),
                     "byte API allocates slots 0..254");
    }
    pool[255].flags = 0x40u;
    check.expect(BMagicRules::AllocFreeSlot(&pool.front().flags, sizeof(StridedSlot), pool.size()) ==
                     BMagicRules::kNoSlot,
                 "byte API returns kNoSlot for unrepresentable slot 255");
    check.expect(pool[255].flags == 0x40u, "byte API leaves unrepresentable slot unmutated");
    check.expect(BMagicRules::AllocFreeSlotWide(&pool.front().flags, sizeof(StridedSlot), pool.size()) == 255u,
                 "wide API allocates slot 255");
    check.expect(pool[255].flags == 0x41u, "wide API preserves unrelated flag bits");
    check.expect(BMagicRules::AllocFreeSlotWide(&pool.front().flags, sizeof(StridedSlot), pool.size()) ==
                     BMagicRules::kNoSlotWide,
                 "wide API reports exhaustion");

    std::vector<StridedSlot> large(300u);
    for (bof3::usize index = 0u; index < large.size(); ++index) {
        check.expect(BMagicRules::AllocFreeSlotWide(&large.front().flags, sizeof(StridedSlot), large.size()) == index,
                     "wide API allocates arbitrary pool indices");
    }
    check.expect(BMagicRules::AllocFreeSlotWide(nullptr, sizeof(StridedSlot), large.size()) == BMagicRules::kNoSlotWide,
                 "wide API rejects null pool");
    check.expect(BMagicRules::AllocFreeSlot(nullptr, sizeof(StridedSlot), large.size()) == BMagicRules::kNoSlot,
                 "byte API rejects null pool");
}

void test_expanded_rules(Checks& check) {
    using bof3::BattleParty;
    using bof3::PartyRoster;
    using bof3::Vitals;

    constexpr auto heal = Vitals::Adjust({Vitals::Gauge::Health, Vitals::Action::Gain, 90000, 120000, 15000});
    static_assert(heal.applied && heal.value == 105000);
    constexpr auto large = Vitals::Adjust(
        {Vitals::Gauge::Health, Vitals::Action::Gain, 1'000'000'000'000, 2'000'000'000'000, 500'000'000'000});
    static_assert(large.applied && large.value == 1'500'000'000'000);

    constexpr bof3::u32 vacant = ~0u;
    std::array<bof3::u32, 8> field{};
    std::array<bof3::u32, 8> battle{};
    field.fill(vacant);
    battle.fill(vacant);
    const PartyRoster roster{};
    PartyRoster::Orders<bof3::u32> orders{field, battle, 0u, vacant};
    for (bof3::usize index = 0u; index < field.size(); ++index) {
        check.expect(roster.Add(orders, 100u + static_cast<bof3::u32>(index)) == PartyRoster::Placement::Appended,
                     "roster appends beyond four members");
        orders.active = index + 1u;
    }
    check.expect(roster.Add(orders, 200u) == PartyRoster::Placement::Full,
                 "full eight-member party rejects an unflagged join");

    BattleParty party{};
    party.spacing = 2.0;
    party.begin(42u, {10.0, 20.0});
    for (bof3::u32 index = 0u; index < 10u; ++index) {
        const auto position = party.Place(300u + index, index, {1.0, 0.0}, 2u);
        check.expect(position.x == 12.0 && position.y == 20.0, "party placement expands beyond four members");
    }
    check.expect(party.members.size() == 10u, "battle party holds ten members");
    check.expect(bof3::BattlePartyDefense(8 * 100, 8u, 150) == 125, "party defense averages beyond four members");
    check.expect(bof3::BMagicRules::ShouldFinishOnZeroTick(0) && !bof3::BMagicRules::ShouldFinishOnZeroTick(0, 1),
                 "zero-tick completion keeps defaults");
}

} // namespace

int main() {
    Checks check;
    bof3::CharacterStats hero{.level = 999};
    check.expect(bof3::LevelUp(hero, {.hp = 1000000, .strength = 200000}) && hero.level == 1000 && hero.hp == 1000000 &&
                     hero.strength == 200000,
                 "wide progression retains values");
    test_slot_pools(check);
    test_expanded_rules(check);
    bof3::PartyState party_state{};
    check.expect(party_state.Valid(), "portable party state starts valid");
    bof3::DialogueStory story{
        .id = "consumer",
        .initial = "end",
        .nodes = {bof3::DialogueNode{"end", bof3::DialogueEnd{"done"}}},
    };
    check.expect(bof3::Validate(story).empty(), "dialogue story validates");
    bof3::DialogueMenu dialogue_menu{};
    check.expect(dialogue_menu.lines_per_page == 3u && dialogue_menu.choices_per_page == 8u,
                 "dialogue menu defaults are available");
    if (check.failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", check.failures);
        return 1;
    }
    return 0;
}
