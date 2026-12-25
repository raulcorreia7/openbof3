#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/encounter_pacing.hpp>
#include <bof3/assets/schema/types.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <type_traits>

namespace {

using namespace bof3;

struct DamageState {
    u32 calls{};
    i32 bonus{};
};

i32 AddBonus(CombatDamageModifier::Context context, i32 damage) noexcept {
    auto& state = *static_cast<DamageState*>(context.owner);
    ++state.calls;
    return damage + state.bonus;
}

struct DistanceState {
    u32 calls{};
    u32 last{};
    bool running{};
};

u32 DoubleDistance(EncounterDistanceModifier::Context context, u32 distance, bool running) noexcept {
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
    REQUIRE(rules.Valid());
    CHECK_FALSE(rules.normal_damage_modifier.Active());
    CHECK(rules.normal_damage_modifier.Modulate(37) == 37);
    CHECK(rules.normal_damage_modifier.Modulate(0) == 0);

    DamageState state{};
    rules.normal_damage_modifier.context.owner = &state;
    rules.normal_damage_modifier.callbacks.final_damage = AddBonus;
    CHECK(rules.normal_damage_modifier.Active());
    CHECK(rules.normal_damage_modifier.Modulate(25) == 25);
    state.bonus = 12;
    CHECK(rules.normal_damage_modifier.Modulate(25) == 37);
    CHECK(rules.normal_damage_modifier.Modulate(-8) == 4);
    CHECK(state.calls == 3u);
    CHECK(rules.Valid());

    rules.damage.scale_damage = [](const BattleScaleDamageInput&) noexcept { return i32{9}; };
    CHECK(rules.Valid());
    CHECK(rules.damage.scale_damage({}) == 9);
    CHECK(rules.normal_damage_modifier.Modulate(rules.damage.scale_damage({})) == 21);

    rules.normal_damage_modifier.callbacks.final_damage = nullptr;
    CHECK_FALSE(rules.normal_damage_modifier.Active());
    CHECK(rules.normal_damage_modifier.Modulate(37) == 37);
    CHECK(rules.damage.scale_damage({}) == 9);
    CHECK(rules.Valid());
}

TEST_CASE("EncounterDistanceModifier modulates final distance and preserves zero percent") {
    EncounterPacing pace{};
    REQUIRE(pace.Valid());
    CHECK_FALSE(pace.distance_modifier.Active());
    CHECK(pace.FinalDistance(100000, false) == 70000);
    CHECK(pace.FinalDistance(100000, true) == 100000);
    CHECK(pace.FinalDistance(0, false) == 0);

    DistanceState state{};
    pace.distance_modifier.context.owner = &state;
    pace.distance_modifier.callbacks.field_distance = DoubleDistance;
    CHECK(pace.distance_modifier.Active());
    CHECK(pace.FinalDistance(100000, false) == 140000);
    CHECK(state.last == 70000);
    CHECK_FALSE(state.running);
    CHECK(pace.FinalDistance(100000, true) == 200000);
    CHECK(state.last == 100000);
    CHECK(state.running);
    CHECK(state.calls == 2u);
    CHECK(pace.Valid());

    pace.percent = 50;
    CHECK(pace.FinalDistance(91, false) == 62);
    CHECK(state.calls == 3u);
    pace.percent = 400;
    constexpr auto kMax = std::numeric_limits<u32>::max();
    CHECK(pace.FinalDistance(kMax, true) == kMax);
    CHECK(state.last == kMax);
    CHECK(state.calls == 4u);

    pace.percent = 0;
    const u32 calls = state.calls;
    CHECK(pace.FinalDistance(100000, true) == 0);
    CHECK(state.calls == calls);
    CHECK(pace.DecideRoute({}, 0) == EncounterPacing::Route::Wait);

    pace.percent = 100;
    pace.distance = [](u32 steps, bool) noexcept { return steps + 5u; };
    CHECK(pace.Valid());
    CHECK(pace.FinalDistance(10, false) == 30);
    CHECK(state.last == 15);
    CHECK(state.calls == calls + 1u);

    pace.distance_modifier.callbacks.field_distance = nullptr;
    CHECK_FALSE(pace.distance_modifier.Active());
    CHECK(pace.FinalDistance(10, false) == 15);
    CHECK(pace.Valid());
}

} // namespace
