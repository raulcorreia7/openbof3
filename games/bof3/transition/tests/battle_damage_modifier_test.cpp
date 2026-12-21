#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "../session_battle_damage.h"
#include "../session_combat.h"

#include <array>
#include <doctest/doctest.h>
#include <limits>

using namespace bof3;

namespace {

CombatFormulas g_formulas{};

struct Probe {
    i32 calls{};
};

i32 double_plus_five(CombatDamageModifier::Context context, i32 damage) noexcept {
    auto& probe = *static_cast<Probe*>(context.owner);
    ++probe.calls;
    return damage * 2 + 5;
}

i32 clamp_high(CombatDamageModifier::Context context, i32) noexcept {
    auto& probe = *static_cast<Probe*>(context.owner);
    ++probe.calls;
    return std::numeric_limits<i32>::max();
}

i32 clamp_low(CombatDamageModifier::Context context, i32) noexcept {
    auto& probe = *static_cast<Probe*>(context.owner);
    ++probe.calls;
    return std::numeric_limits<i32>::min();
}

struct FormulaFixture {
    Probe probe{};

    FormulaFixture() {
        g_formulas = CombatFormulas{};
        g_formulas.normal_damage_modifier.context.owner = &probe;
        g_formulas.normal_damage_modifier.callbacks.final_damage = &double_plus_five;
    }

    ~FormulaFixture() { g_formulas = CombatFormulas{}; }
};

constexpr std::array<u8, 12> kDivisors{10, 11, 12, 13, 14, 15, 16, 18, 20, 0, 0, 0};

} // namespace

const bof3::CombatFormulas& session_combat() {
    return g_formulas;
}

TEST_CASE("battle damage final modifier: direct calls stay retail and apply once for players") {
    FormulaFixture fixture;
    const i32 retail = g_formulas.damage.scale_damage(BattleScaleDamageInput{100, 256, 0, 0, 0});
    CHECK(session_battle_scale_damage(100, 256, 0, 0, 0) == retail);
    CHECK(fixture.probe.calls == 0);

    CHECK(session_battle_final_damage(37, 0) == 37);
    CHECK(fixture.probe.calls == 0);
    CHECK(session_battle_final_damage(37, 1) == 79);
    CHECK(fixture.probe.calls == 1);
    CHECK(session_battle_final_damage(0, 1) == 0);
    CHECK(fixture.probe.calls == 1);

    g_formulas.normal_damage_modifier = {};
    CHECK(session_battle_scale_damage(100, 256, 0, 0, 0) == retail);
    CHECK(session_battle_final_damage(37, 1) == 37);
    CHECK(session_battle_final_damage(-9, 1) == -9);
    CHECK(session_battle_final_damage(0, 1) == 0);
}

TEST_CASE("battle damage final modifier: party hit applies once after party base and scaling") {
    FormulaFixture fixture;
    const BattlePartyBaseDamageInput party_input{100, 40, 30, false, 10, kDivisors, 0, 1};
    const i32 expected_base = g_formulas.damage.party_base_damage(party_input);
    const i32 base = session_battle_party_base_damage(100, 40, 30, 0, 10, kDivisors.data(),
                                                      static_cast<unsigned>(kDivisors.size()), 0, 1);
    CHECK(base == expected_base);
    CHECK(fixture.probe.calls == 0);

    const i32 scaled = session_battle_scale_damage(base, 256, 0, 0, 0);
    CHECK(scaled == g_formulas.damage.scale_damage(BattleScaleDamageInput{base, 256, 0, 0, 0}));
    CHECK(fixture.probe.calls == 0);
    CHECK(session_battle_final_damage(scaled, 1) == scaled * 2 + 5);
    CHECK(fixture.probe.calls == 1);
}

TEST_CASE("battle damage final modifier: critical applies once and does not boost the crit bonus roll") {
    FormulaFixture fixture;
    const i32 base = session_battle_base_damage(50, 20, 0, 0);
    CHECK(base == g_formulas.damage.base_damage(BattleBaseDamageInput{50, 20, false, 0}));
    const i32 scaled = session_battle_scale_damage(base, 256, 0, 0, 0);
    const i32 bonus = session_battle_scale_damage(base, 256, 0, 0, 0);
    const i32 critical = session_battle_critical_damage(scaled, bonus / 4);
    CHECK(critical == g_formulas.damage.critical_damage(BattleCriticalInput{scaled, bonus / 4}));
    CHECK(fixture.probe.calls == 0);

    const i32 boosted = session_battle_final_damage(critical, 1);
    CHECK(boosted == critical * 2 + 5);
    CHECK(fixture.probe.calls == 1);
}

TEST_CASE("battle damage final modifier: enemy hit is not boosted") {
    FormulaFixture fixture;
    const i32 base = session_battle_base_damage(50, 20, 0, 0);
    const i32 scaled = session_battle_scale_damage(base, 256, 0, 0, 0);
    const i32 bonus = session_battle_scale_damage(base, 256, 0, 0, 0);
    const i32 critical = session_battle_critical_damage(scaled, bonus / 4);
    CHECK(fixture.probe.calls == 0);

    CHECK(session_battle_final_damage(critical, 0) == critical);
    CHECK(fixture.probe.calls == 0);
}

TEST_CASE("battle damage final modifier: no modifier keeps retail parity") {
    g_formulas = CombatFormulas{};
    const i32 base = session_battle_base_damage(50, 20, 0, 0);
    CHECK(base == g_formulas.damage.base_damage(BattleBaseDamageInput{50, 20, false, 0}));
    const i32 party = session_battle_party_base_damage(100, 40, 30, 0, 10, kDivisors.data(),
                                                       static_cast<unsigned>(kDivisors.size()), 0, 1);
    CHECK(party ==
          g_formulas.damage.party_base_damage(BattlePartyBaseDamageInput{100, 40, 30, false, 10, kDivisors, 0, 1}));
    const i32 scaled = session_battle_scale_damage(base, 256, 0, 0, 0);
    CHECK(scaled == g_formulas.damage.scale_damage(BattleScaleDamageInput{base, 256, 0, 0, 0}));
    const i32 critical = session_battle_critical_damage(scaled, scaled / 4);
    CHECK(critical == g_formulas.damage.critical_damage(BattleCriticalInput{scaled, scaled / 4}));
    CHECK(session_battle_final_damage(critical, 1) == critical);
    CHECK(session_battle_final_damage(critical, 0) == critical);
}

TEST_CASE("battle damage final modifier: results saturate to the s16 hit domain") {
    FormulaFixture fixture;
    g_formulas.normal_damage_modifier.callbacks.final_damage = &clamp_high;
    CHECK(session_battle_final_damage(1, 1) == std::numeric_limits<i16>::max());
    CHECK(fixture.probe.calls == 1);

    g_formulas.normal_damage_modifier.callbacks.final_damage = &clamp_low;
    CHECK(session_battle_final_damage(1, 1) == std::numeric_limits<i16>::min());
    CHECK(fixture.probe.calls == 2);
}
