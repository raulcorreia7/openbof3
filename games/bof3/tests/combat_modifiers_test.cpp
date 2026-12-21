#include <bof3/combat_formulas.hpp>
#include <bof3/encounter_pacing.hpp>
#include <bof3/types.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <type_traits>

namespace {

using namespace bof3;

struct DamageState {
    u32 calls{};
    i32 bonus{};
};

i32 add_bonus(CombatDamageModifier::Context context, i32 damage) noexcept {
    auto& state = *static_cast<DamageState*>(context.owner);
    ++state.calls;
    return damage + state.bonus;
}

struct DistanceState {
    u32 calls{};
    u32 last{};
    bool running{};
};

u32 double_distance(EncounterDistanceModifier::Context context, u32 distance, bool running) noexcept {
    auto& state = *static_cast<DistanceState*>(context.owner);
    ++state.calls;
    state.last = distance;
    state.running = running;
    return distance > std::numeric_limits<u32>::max() / 2u ? std::numeric_limits<u32>::max() : distance * 2u;
}

TEST_CASE("CombatDamageModifier is optional, non-owning and independent of BattleDamage") {
    static_assert(std::is_trivially_copyable_v<CombatDamageModifier>);
    static_assert(std::is_trivially_copyable_v<EncounterDistanceModifier>);

    CombatFormulas rules{};
    REQUIRE(rules.valid());
    CHECK_FALSE(rules.normal_damage_modifier.active());
    CHECK(rules.normal_damage_modifier.modulate(37) == 37);
    CHECK(rules.normal_damage_modifier.modulate(0) == 0);

    DamageState state{};
    rules.normal_damage_modifier.context.owner = &state;
    rules.normal_damage_modifier.callbacks.final_damage = add_bonus;
    CHECK(rules.normal_damage_modifier.active());
    CHECK(rules.normal_damage_modifier.modulate(25) == 25);
    state.bonus = 12;
    CHECK(rules.normal_damage_modifier.modulate(25) == 37);
    CHECK(rules.normal_damage_modifier.modulate(-8) == 4);
    CHECK(state.calls == 3u);
    CHECK(rules.valid());

    rules.damage.scale_damage = [](const BattleScaleDamageInput&) noexcept { return i32{9}; };
    CHECK(rules.valid());
    CHECK(rules.damage.scale_damage({}) == 9);
    CHECK(rules.normal_damage_modifier.modulate(rules.damage.scale_damage({})) == 21);

    rules.normal_damage_modifier.callbacks.final_damage = nullptr;
    CHECK_FALSE(rules.normal_damage_modifier.active());
    CHECK(rules.normal_damage_modifier.modulate(37) == 37);
    CHECK(rules.damage.scale_damage({}) == 9);
    CHECK(rules.valid());
}

TEST_CASE("EncounterDistanceModifier modulates final distance and preserves zero percent") {
    EncounterPacing pace{};
    REQUIRE(pace.valid());
    CHECK_FALSE(pace.distance_modifier.active());
    CHECK(pace.final_distance(100000, false) == 70000);
    CHECK(pace.final_distance(100000, true) == 100000);
    CHECK(pace.final_distance(0, false) == 0);

    DistanceState state{};
    pace.distance_modifier.context.owner = &state;
    pace.distance_modifier.callbacks.field_distance = double_distance;
    CHECK(pace.distance_modifier.active());
    CHECK(pace.final_distance(100000, false) == 140000);
    CHECK(state.last == 70000);
    CHECK_FALSE(state.running);
    CHECK(pace.final_distance(100000, true) == 200000);
    CHECK(state.last == 100000);
    CHECK(state.running);
    CHECK(state.calls == 2u);
    CHECK(pace.valid());

    pace.percent = 50;
    CHECK(pace.final_distance(91, false) == 62);
    CHECK(state.calls == 3u);
    pace.percent = 400;
    constexpr auto max = std::numeric_limits<u32>::max();
    CHECK(pace.final_distance(max, true) == max);
    CHECK(state.last == max);
    CHECK(state.calls == 4u);

    pace.percent = 0;
    const u32 calls = state.calls;
    CHECK(pace.final_distance(100000, true) == 0);
    CHECK(state.calls == calls);
    CHECK(pace.decide_route({}, 0) == EncounterPacing::Route::Wait);

    pace.percent = 100;
    pace.distance = [](u32 steps, bool) noexcept { return steps + 5u; };
    CHECK(pace.valid());
    CHECK(pace.final_distance(10, false) == 30);
    CHECK(state.last == 15);
    CHECK(state.calls == calls + 1u);

    pace.distance_modifier.callbacks.field_distance = nullptr;
    CHECK_FALSE(pace.distance_modifier.active());
    CHECK(pace.final_distance(10, false) == 15);
    CHECK(pace.valid());
}

} // namespace
