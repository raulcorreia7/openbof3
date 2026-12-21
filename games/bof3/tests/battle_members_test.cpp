#include <bof3/battle_members.hpp>
#include <bof3/battle_party.hpp>
#include <bof3/types.hpp>
#include <engine/core/rng.hpp>

#include "fixtures/battle_members_fixture.hpp"
#include "sys/battle_members.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>
#include <iterator>
#include <limits>
#include <vector>

namespace {

using namespace bof3;
using Store = BattleMemberStore;
using Fixture = transition::BattleMembersFixture;
using Point = EncounterLayout::Point;
using Rng = engine::core::Xoshiro256PlusPlus;

struct Marker {
    i32 value{};
};

u32 link_count(const entt::registry& registry) {
    const auto* links = registry.storage<BattleCharacterLink>();
    return links ? static_cast<u32>(links->size()) : 0u;
}

usize entity_count(const entt::registry& registry) {
    const auto* entities = registry.storage<entt::entity>();
    return entities ? entities->size() : 0u;
}

entt::entity member_entity(const entt::registry& registry, u32 character, u32 order) {
    const auto view = registry.view<const BattleMember>();
    for (const auto entity : view) {
        const auto& member = view.get<const BattleMember>(entity);
        if (member.character == character && member.order == order) return entity;
    }
    return entt::null;
}

std::vector<BattleMember> ordered_members(const entt::registry& registry) {
    std::vector<BattleMember> result;
    const auto view = registry.view<const BattleMember>();
    for (const auto entity : view) result.push_back(view.get<const BattleMember>(entity));
    std::sort(result.begin(), result.end(),
              [](const BattleMember& lhs, const BattleMember& rhs) { return lhs.order < rhs.order; });
    return result;
}

void check_oracle(const std::vector<BattleMember>& entries, const BattleParty& oracle) {
    REQUIRE(entries.size() == oracle.members.size());
    for (usize i = 0; i < entries.size(); ++i) {
        if (i != 0) CHECK(entries[i - 1].order < entries[i].order);
        CHECK(entries[i].character == oracle.members[i].character);
        CHECK(entries[i].slot == static_cast<u32>(oracle.members[i].slot));
        CHECK(entries[i].x == oracle.members[i].position.x);
        CHECK(entries[i].y == oracle.members[i].position.y);
    }
}

bool erase_oracle(BattleParty& oracle, u32 character) {
    const auto found =
        std::find_if(oracle.members.rbegin(), oracle.members.rend(),
                     [character](const BattleParty::Member& member) { return member.character == character; });
    if (found == oracle.members.rend()) return false;
    oracle.members.erase(std::prev(found.base()));
    return true;
}

bool project_place(const BattleMembers& members, u32 character, u32 slot, Point offset, u32 direction,
                   Point* output = nullptr) {
    Point at{};
    if (!members.position(offset, direction, &at)) return false;
    constexpr f64 cell = 65536;
    const auto fits = [](f64 value) noexcept {
        return value >= std::numeric_limits<i32>::min() / cell && value <= std::numeric_limits<i32>::max() / cell;
    };
    if (!fits(at.x) || !fits(at.y)) return false;
    if (!members.append(character, slot, at)) return false;
    if (output) *output = at;
    return true;
}

TEST_CASE("BattleMembers own formations per world and clear on reseed, exit and unload") {
    entt::registry first;
    entt::registry second;
    const auto one = Store::bind(first);
    const auto two = Store::bind(second);
    REQUIRE(one.valid());
    REQUIRE(two.valid());

    REQUIRE(one.begin(7, {3.5, 5.0}, 2.0));
    REQUIRE(two.begin(9, {-1.0, 2.0}, 0.5));

    Point out{};
    REQUIRE(one.place(4, 300, {1.0, -0.5}, 1, &out));
    CHECK(out.x == 2.5);
    CHECK(out.y == 3.0);
    REQUIRE(two.place(4, 1, {1.0, -0.5}, 2, &out));
    CHECK(out.x == -0.5);
    CHECK(out.y == 1.75);

    BattleMember member{};
    REQUIRE(one.find(4, &member));
    CHECK(member.character == 4);
    CHECK(member.slot == 300);
    CHECK(member.order == 0);
    CHECK(member.x == 2.5);
    CHECK(member.y == 3.0);
    const auto linked = Store::entity_of(first, 4);
    REQUIRE(linked != entt::null);
    CHECK(first.get<BattleCharacterLink>(linked).character == 4);
    CHECK_FALSE(first.any_of<BattleMember>(linked));
    const auto entry = member_entity(first, 4, 0);
    REQUIRE(entry != entt::null);
    CHECK(first.get<BattleMember>(entry) == member);
    REQUIRE(two.find(4, &member));
    CHECK(member.slot == 1);
    CHECK(link_count(first) == 1u);
    CHECK(link_count(second) == 1u);

    BattleFormation formation{};
    REQUIRE(one.formation(&formation));
    CHECK(formation.encounter == 7);
    CHECK(formation.spacing == 2.0);
    CHECK(formation.origin_x == 3.5);
    CHECK(formation.origin_y == 5.0);
    REQUIRE(two.formation(&formation));
    CHECK(formation.encounter == 9);
    CHECK(formation.spacing == 0.5);

    REQUIRE(one.begin(8, {}, 1.0));
    CHECK(one.count() == 0u);
    CHECK_FALSE(one.find(4, &member));
    REQUIRE(one.formation(&formation));
    CHECK(formation.encounter == 8);
    CHECK(first.valid(linked));
    CHECK_FALSE(first.valid(entry));
    CHECK(two.count() == 1u);
    REQUIRE(two.find(4, &member));
    CHECK(member.x == -0.5);
    CHECK(member.y == 1.75);

    REQUIRE(one.place(12, 999, {0.25, 0.75}, 2, nullptr));
    CHECK(one.count() == 1u);
    one.clear();
    CHECK(one.count() == 0u);
    CHECK_FALSE(one.find(12, &member));
    CHECK_FALSE(one.formation(&formation));
    CHECK(first.valid(linked));
    CHECK(Store::entity_of(first, 12) != entt::null);
    CHECK(two.count() == 1u);
    REQUIRE(two.formation(&formation));
    CHECK(formation.encounter == 9);

    two.reset();
    CHECK(two.count() == 0u);
    CHECK_FALSE(two.formation(&formation));
    CHECK(link_count(second) == 0u);
    const auto* links = static_cast<const entt::registry&>(second).storage<BattleCharacterLink>();
    if (links) CHECK(links->empty());
}

TEST_CASE("BattleMembers handle recycled entities, duplicate links and preserve non-owned components") {
    entt::registry registry;
    const auto members = Store::bind(registry);
    REQUIRE(members.begin(3, {1.0, 2.0}, 1.0));
    REQUIRE(members.place(11, 260, {0.0, 0.0}, 0, nullptr));

    const auto link = Store::entity_of(registry, 11);
    REQUIRE(link != entt::null);
    const auto old_entry = member_entity(registry, 11, 0);
    REQUIRE(old_entry != entt::null);
    CHECK(old_entry != link);
    CHECK(members.count() == 1u);

    registry.destroy(old_entry);
    CHECK(members.count() == 0u);
    BattleMember member{};
    CHECK_FALSE(members.find(11, &member));
    CHECK(registry.valid(link));
    CHECK(Store::entity_of(registry, 11) == link);

    REQUIRE(members.place(11, 261, {0.5, -0.5}, 2, nullptr));
    const auto recycled = member_entity(registry, 11, 0);
    REQUIRE(recycled != entt::null);
    CHECK(entt::to_integral(recycled) != entt::to_integral(old_entry));
    REQUIRE(members.find(11, &member));
    CHECK(member.slot == 261);
    CHECK(member.x == 1.5);
    CHECK(member.y == 1.5);

    const auto owners = static_cast<const entt::registry&>(registry).view<const BattleFormation>();
    REQUIRE_FALSE(owners.empty());
    registry.destroy(*owners.begin());
    BattleFormation formation{};
    CHECK_FALSE(members.formation(&formation));
    CHECK_FALSE(members.position({0.0, 0.0}, 0, nullptr));
    const auto before = ordered_members(registry);
    CHECK_FALSE(members.append(11, 1, {0.0, 0.0}));
    CHECK(ordered_members(registry) == before);
    CHECK(link_count(registry) == 1u);
    REQUIRE(members.begin(4, {-2.0, 7.0}, 3.0));
    REQUIRE(members.formation(&formation));
    CHECK(formation.encounter == 4);

    const auto entity = registry.create();
    registry.emplace<Marker>(entity, Marker{7});
    CHECK(Store::link(registry, entity, 55) == entity);
    REQUIRE(members.place(55, 300, {1.0, 1.0}, 2, nullptr));
    CHECK(registry.all_of<BattleCharacterLink, Marker>(entity));
    CHECK_FALSE(registry.any_of<BattleMember>(entity));
    CHECK(Store::entity_of(registry, 55) == entity);
    const auto entry55 = member_entity(registry, 55, 0);
    REQUIRE(entry55 != entt::null);
    CHECK(entry55 != entity);

    const auto duplicate = registry.create();
    registry.emplace<BattleCharacterLink>(duplicate, BattleCharacterLink{55});
    CHECK(Store::link(registry, entity, 55) == entity);
    CHECK_FALSE(registry.any_of<BattleCharacterLink>(duplicate));
    CHECK_FALSE(registry.valid(duplicate));

    const auto keep = registry.create();
    registry.emplace<Marker>(keep, Marker{9});
    registry.emplace<BattleCharacterLink>(keep, BattleCharacterLink{56});
    const auto duplicate_with_marker = registry.create();
    registry.emplace<Marker>(duplicate_with_marker, Marker{8});
    registry.emplace<BattleCharacterLink>(duplicate_with_marker, BattleCharacterLink{56});
    CHECK(Store::link(registry, duplicate_with_marker, 56) == duplicate_with_marker);
    CHECK(registry.valid(keep));
    CHECK(registry.get<Marker>(keep).value == 9);
    CHECK_FALSE(registry.any_of<BattleCharacterLink>(keep));
    CHECK(registry.valid(duplicate_with_marker));
    CHECK(registry.get<Marker>(duplicate_with_marker).value == 8);
    CHECK(registry.get<BattleCharacterLink>(duplicate_with_marker).character == 56);

    const auto stale = registry.create();
    registry.emplace<BattleMember>(stale, BattleMember{77, 0, 0, 0.0, 0.0});
    members.reset();
    CHECK(registry.valid(entity));
    CHECK(registry.get<Marker>(entity).value == 7);
    CHECK_FALSE(registry.any_of<BattleCharacterLink, BattleMember, BattleFormation>(entity));
    CHECK(registry.valid(keep));
    CHECK(registry.any_of<Marker>(keep));
    CHECK_FALSE(registry.any_of<BattleCharacterLink, BattleMember, BattleFormation>(keep));
    CHECK(registry.valid(duplicate_with_marker));
    CHECK(registry.any_of<Marker>(duplicate_with_marker));
    CHECK_FALSE(registry.any_of<BattleCharacterLink, BattleMember, BattleFormation>(duplicate_with_marker));
    CHECK_FALSE(registry.valid(stale));
    CHECK_FALSE(registry.valid(entry55));
    CHECK(members.count() == 0u);
    CHECK(link_count(registry) == 0u);
}

struct Step {
    u32 character{};
    u32 slot{};
    Point offset{};
    u32 direction{};
};

struct FixtureState {
    bool formed{};
    BattleFormation formation{};
    std::vector<BattleMember> members{};

    friend bool operator==(const FixtureState&, const FixtureState&) = default;
};

FixtureState fixture_state(const Fixture& fixture) {
    return {fixture.formed, fixture.formation, fixture.members};
}

struct StoreState {
    u32 count{};
    bool has_formation{};
    BattleFormation formation{};
    u32 links{};
    usize entities{};
    std::vector<BattleMember> members{};

    friend bool operator==(const StoreState&, const StoreState&) = default;
};

TEST_CASE("BattleMembers keep appended duplicate placements and match the independent BattleParty oracle") {
    BattleParty oracle{};
    oracle.spacing = 1.5;
    oracle.begin(7, {3.5, 5.0});

    entt::registry registry;
    const auto members = Store::bind(registry);
    Fixture fixture;
    const auto fixture_members = fixture.bind();
    REQUIRE(members.begin(7, {3.5, 5.0}, 1.5));
    REQUIRE(fixture_members.begin(7, {3.5, 5.0}, 1.5));

    const std::array<Step, 8> steps{{
        {4, 2, {1.0, -0.5}, 1},
        {7, 0, {0.5, 0.25}, 2},
        {4, 1, {-0.75, 0.5}, 3},
        {4, 2, {0.0, 0.0}, 0},
        {7, 1, {0.25, -0.25}, 1},
        {4, 1, {1.0, 1.0}, 2},
        {9, 0, {-0.5, 0.5}, 0},
        {4, 0, {0.5, -0.5}, 3},
    }};
    constexpr std::array<u32, 8> links_per_step{1, 2, 2, 2, 2, 2, 3, 3};
    for (usize step_index = 0; step_index < steps.size(); ++step_index) {
        const auto& step = steps[step_index];
        const auto expected = oracle.place(step.character, step.slot, step.offset, step.direction);
        Point store_position{};
        Point fixture_position{};
        REQUIRE(members.place(step.character, step.slot, step.offset, step.direction, &store_position));
        REQUIRE(fixture_members.place(step.character, step.slot, step.offset, step.direction, &fixture_position));
        CHECK(store_position.x == expected.x);
        CHECK(store_position.y == expected.y);
        CHECK(fixture_position.x == expected.x);
        CHECK(fixture_position.y == expected.y);
        const auto entries = ordered_members(registry);
        check_oracle(entries, oracle);
        CHECK(entries == fixture.members);
        CHECK(members.count() == oracle.members.size());
        CHECK(fixture_members.count() == oracle.members.size());
        CHECK(link_count(registry) == links_per_step[step_index]);
    }

    const auto link7 = Store::entity_of(registry, 7);
    REQUIRE(link7 != entt::null);
    REQUIRE(members.erase(7));
    REQUIRE(fixture_members.erase(7));
    REQUIRE(erase_oracle(oracle, 7));
    const auto erased_entities = entity_count(registry);
    const auto extra = oracle.place(7, 0, {0.25, -0.25}, 1);
    Point extra_store{};
    Point extra_fixture{};
    REQUIRE(members.place(7, 0, {0.25, -0.25}, 1, &extra_store));
    REQUIRE(fixture_members.place(7, 0, {0.25, -0.25}, 1, &extra_fixture));
    CHECK(extra_store.x == extra.x);
    CHECK(extra_store.y == extra.y);
    CHECK(extra_fixture.x == extra.x);
    CHECK(extra_fixture.y == extra.y);
    CHECK(entity_count(registry) == erased_entities);
    const auto appended = ordered_members(registry);
    check_oracle(appended, oracle);
    CHECK(appended == fixture.members);
    CHECK(appended.back().character == 7);
    CHECK(appended.back().order == 8);
    CHECK(Store::entity_of(registry, 7) == link7);
    CHECK(link_count(registry) == 3u);

    BattleMember first{};
    BattleMember fixture_first{};
    REQUIRE(members.find(4, &first));
    REQUIRE(fixture_members.find(4, &fixture_first));
    CHECK(first == fixture_first);
    CHECK(first.character == 4);
    CHECK(first.order == 0);
    CHECK(first.slot == 2);

    const auto link4 = Store::entity_of(registry, 4);
    REQUIRE(link4 != entt::null);
    while (erase_oracle(oracle, 4)) {
        REQUIRE(members.erase(4));
        REQUIRE(fixture_members.erase(4));
        const auto entries = ordered_members(registry);
        check_oracle(entries, oracle);
        CHECK(entries == fixture.members);
        CHECK(Store::entity_of(registry, 4) == link4);
    }
    CHECK_FALSE(members.erase(4));
    CHECK_FALSE(fixture_members.erase(4));
    CHECK(link_count(registry) == 3u);

    oracle.spacing = 2.5;
    oracle.begin(8, {2.0, 2.0});
    REQUIRE(members.begin(8, {2.0, 2.0}, 2.5));
    REQUIRE(fixture_members.begin(8, {2.0, 2.0}, 2.5));
    CHECK(members.count() == 0u);
    CHECK(fixture_members.count() == 0u);
    CHECK(Store::entity_of(registry, 4) == link4);
    CHECK(fixture_state(fixture).formed);
    CHECK(fixture_state(fixture).formation.encounter == 8u);
    CHECK(fixture_state(fixture).formation.spacing == 2.5);

    const auto reusing = oracle.place(4, 1, {0.5, -0.25}, 3);
    Point reused_position{};
    REQUIRE(members.place(4, 1, {0.5, -0.25}, 3, &reused_position));
    REQUIRE(fixture_members.place(4, 1, {0.5, -0.25}, 3, &reused_position));
    CHECK(reused_position.x == reusing.x);
    CHECK(reused_position.y == reusing.y);
    CHECK(Store::entity_of(registry, 4) == link4);
    CHECK(ordered_members(registry) == fixture.members);
    check_oracle(ordered_members(registry), oracle);

    members.clear();
    fixture_members.clear();
    CHECK(members.count() == 0u);
    CHECK(fixture_members.count() == 0u);
    CHECK(Store::entity_of(registry, 4) == link4);
    CHECK_FALSE(fixture_state(fixture).formed);

    constexpr Point far{40000.0, 0.0};
    CHECK_FALSE(project_place(members, 4, 2, far, 0));
    CHECK_FALSE(project_place(fixture_members, 4, 2, far, 0));
    CHECK(Store::entity_of(registry, 4) == link4);
    CHECK(members.count() == 0u);
    CHECK(fixture_members.count() == 0u);

    members.reset();
    fixture_members.reset();
    CHECK(Store::entity_of(registry, 4) == entt::null);
    CHECK(link_count(registry) == 0u);
    CHECK(members.count() == 0u);
    CHECK(fixture_members.count() == 0u);
}

TEST_CASE("BattleMembers validate projection before mutation across lifecycle boundaries") {
    constexpr Point far{40000.0, 0.0};

    entt::registry registry;
    const auto members = Store::bind(registry);
    REQUIRE(members.begin(5, {1.0, 2.0}, 1.5));
    auto store_before = [&] {
        StoreState state{};
        state.count = Store::count(registry);
        state.has_formation = static_cast<const entt::registry&>(registry).view<const BattleFormation>().size() != 0u;
        if (state.has_formation) {
            const auto view = static_cast<const entt::registry&>(registry).view<const BattleFormation>();
            state.formation = view.get<const BattleFormation>(*view.begin());
        }
        state.links = link_count(registry);
        state.entities = entity_count(registry);
        state.members = ordered_members(registry);
        return state;
    };
    auto expected = store_before();
    Point untouched{77.0, 88.0};
    CHECK_FALSE(project_place(members, 4, 300, far, 0, &untouched));
    CHECK(untouched.x == 77.0);
    CHECK(untouched.y == 88.0);
    CHECK(store_before() == expected);

    REQUIRE(members.place(4, 300, {1.0, -0.5}, 1, nullptr));
    REQUIRE(members.place(4, 301, {0.5, 0.5}, 2, nullptr));
    expected = store_before();
    CHECK_FALSE(project_place(members, 4, 302, far, 0, &untouched));
    CHECK(store_before() == expected);

    REQUIRE(members.erase(4));
    expected = store_before();
    CHECK_FALSE(project_place(members, 4, 303, {0.0, 40000.0}, 3, &untouched));
    CHECK(store_before() == expected);

    members.clear();
    expected = store_before();
    CHECK_FALSE(project_place(members, 4, 304, far, 0));
    CHECK_FALSE(project_place(members, 4, 304, {0.0, 0.0}, 0));
    CHECK(store_before() == expected);

    REQUIRE(members.begin(6, {0.0, 0.0}, 1.0));
    expected = store_before();
    CHECK_FALSE(project_place(members, 4, 1, far, 0));
    CHECK(store_before() == expected);

    members.reset();
    expected = store_before();
    CHECK_FALSE(project_place(members, 4, 1, far, 0));
    CHECK_FALSE(project_place(members, 4, 1, {1.0, 1.0}, 0));
    CHECK_FALSE(members.append(4, 1, {0.0, 0.0}));
    CHECK(store_before() == expected);

    Fixture fixture;
    const auto fx = fixture.bind();
    REQUIRE(fx.begin(5, {1.0, 2.0}, 1.5));
    auto fixture_expected = fixture_state(fixture);
    CHECK_FALSE(project_place(fx, 4, 300, far, 0, &untouched));
    CHECK(fixture_state(fixture) == fixture_expected);

    REQUIRE(fx.place(4, 300, {1.0, -0.5}, 1, nullptr));
    REQUIRE(fx.place(4, 301, {0.5, 0.5}, 2, nullptr));
    fixture_expected = fixture_state(fixture);
    CHECK_FALSE(project_place(fx, 4, 302, far, 0));
    CHECK(fixture_state(fixture) == fixture_expected);

    REQUIRE(fx.erase(4));
    fixture_expected = fixture_state(fixture);
    CHECK_FALSE(project_place(fx, 4, 303, {0.0, 40000.0}, 3));
    CHECK(fixture_state(fixture) == fixture_expected);

    fx.clear();
    fixture_expected = fixture_state(fixture);
    CHECK_FALSE(project_place(fx, 4, 304, far, 0));
    CHECK_FALSE(project_place(fx, 4, 304, {0.0, 0.0}, 0));
    CHECK(fixture_state(fixture) == fixture_expected);

    REQUIRE(fx.begin(6, {0.0, 0.0}, 1.0));
    fixture_expected = fixture_state(fixture);
    CHECK_FALSE(project_place(fx, 4, 1, far, 0));
    CHECK(fixture_state(fixture) == fixture_expected);

    fx.reset();
    fixture_expected = fixture_state(fixture);
    CHECK_FALSE(project_place(fx, 4, 1, far, 0));
    CHECK_FALSE(project_place(fx, 4, 1, {1.0, 1.0}, 0));
    CHECK_FALSE(fx.append(4, 1, {0.0, 0.0}));
    CHECK(fixture_state(fixture) == fixture_expected);
}

struct SeedInput {
    u32 encounter{};
    f64 spacing{};
    Point origin{};
    std::array<u32, 8> characters{};
    std::array<u32, 8> slots{};
    std::array<Point, 8> offsets{};
    std::array<u32, 8> directions{};
};

struct Outcomes {
    std::array<u32, 8> slots{};
    std::array<f64, 8> xs{};
    std::array<f64, 8> ys{};
    u32 encounter{};
    f64 spacing{};
};

SeedInput make_input(u64 seed) {
    Rng rng{seed};
    SeedInput input{};
    input.encounter = static_cast<u32>(rng.range(0, 64));
    input.spacing = 0.25 * static_cast<f64>(rng.range(1, 8));
    input.origin = {static_cast<f64>(rng.range(0, 200)) / 3.0, static_cast<f64>(rng.range(0, 200)) / 3.0};
    for (usize i = 0; i < input.characters.size(); ++i) {
        input.characters[i] = 512u + static_cast<u32>(i) * 17u + static_cast<u32>(seed % 13u);
        input.slots[i] = i == 0 ? 300u + static_cast<u32>(seed % 7u) : static_cast<u32>(rng.range(0, 700));
        input.offsets[i] = {static_cast<f64>(rng.range(0, 16)) / 4.0 - 2.0,
                            static_cast<f64>(rng.range(0, 16)) / 4.0 - 2.0};
        input.directions[i] = static_cast<u32>(rng.range(0, 7));
    }
    return input;
}

Outcomes run_ecs(entt::registry& registry, const SeedInput& input) {
    const auto members = Store::bind(registry);
    REQUIRE(members.valid());
    REQUIRE(members.begin(input.encounter, input.origin, input.spacing));
    Outcomes outcomes{};
    outcomes.encounter = input.encounter;
    outcomes.spacing = input.spacing;
    for (usize i = 0; i < input.characters.size(); ++i) {
        Point position{};
        REQUIRE(members.place(input.characters[i], input.slots[i], input.offsets[i], input.directions[i], &position));
        BattleMember member{};
        REQUIRE(members.find(input.characters[i], &member));
        CHECK(member.slot == input.slots[i]);
        outcomes.slots[i] = member.slot;
        outcomes.xs[i] = member.x;
        outcomes.ys[i] = member.y;
        CHECK(member.x == position.x);
        CHECK(member.y == position.y);
    }
    CHECK(members.count() == input.characters.size());
    return outcomes;
}

TEST_CASE("BattleMembers match standalone BattleParty across repeated seeds and interleaved worlds") {
    constexpr std::array<u64, 8> seeds{1, 2, 7, 42, 123456789, 0x0123456789abcdefULL, 0xffffffffULL, 0};
    for (const auto seed : seeds) {
        const auto input = make_input(seed);

        BattleParty pure{};
        pure.spacing = input.spacing;
        pure.begin(input.encounter, input.origin);
        for (usize i = 0; i < input.characters.size(); ++i) {
            const auto expected = pure.place(input.characters[i], static_cast<usize>(input.slots[i]), input.offsets[i],
                                             input.directions[i]);
            REQUIRE(pure.members.size() == i + 1);
            CHECK(pure.members.back().character == input.characters[i]);
            CHECK(pure.members.back().slot == input.slots[i]);
            CHECK(pure.members.back().position.x == expected.x);
            CHECK(pure.members.back().position.y == expected.y);
        }

        entt::registry first;
        entt::registry second;
        const auto first_members = Store::bind(first);
        const auto second_members = Store::bind(second);
        REQUIRE(first_members.begin(input.encounter, input.origin, input.spacing));
        REQUIRE(second_members.begin(input.encounter, input.origin, input.spacing));
        for (usize i = 0; i < input.characters.size(); ++i) {
            Point first_position{};
            Point second_position{};
            REQUIRE(first_members.place(input.characters[i], input.slots[i], input.offsets[i], input.directions[i],
                                        &first_position));
            REQUIRE(second_members.place(input.characters[i], input.slots[i], input.offsets[i], input.directions[i],
                                         &second_position));
            const auto& expected = pure.members[i].position;
            CHECK(first_position.x == expected.x);
            CHECK(first_position.y == expected.y);
            CHECK(second_position.x == expected.x);
            CHECK(second_position.y == expected.y);
        }

        BattleFormation formation{};
        REQUIRE(first_members.formation(&formation));
        CHECK(formation.encounter == input.encounter);
        CHECK(formation.spacing == input.spacing);
        CHECK(formation.origin_x == input.origin.x);
        CHECK(formation.origin_y == input.origin.y);
        REQUIRE(second_members.formation(&formation));
        CHECK(formation.encounter == input.encounter);

        check_oracle(ordered_members(first), pure);
        check_oracle(ordered_members(second), pure);
        for (const auto& pure_member : pure.members) {
            BattleMember first_member{};
            BattleMember second_member{};
            REQUIRE(first_members.find(static_cast<u32>(pure_member.character), &first_member));
            REQUIRE(second_members.find(static_cast<u32>(pure_member.character), &second_member));
            CHECK(first_member.slot == pure_member.slot);
            CHECK(first_member.x == pure_member.position.x);
            CHECK(first_member.y == pure_member.position.y);
            CHECK(second_member == first_member);
        }

        const auto repeated = run_ecs(second, input);
        CHECK(repeated.encounter == input.encounter);
        CHECK(repeated.spacing == input.spacing);
        for (usize i = 0; i < input.characters.size(); ++i) {
            CHECK(repeated.slots[i] == input.slots[i]);
            CHECK(repeated.xs[i] == pure.members[i].position.x);
            CHECK(repeated.ys[i] == pure.members[i].position.y);
        }
    }
}

} // namespace
