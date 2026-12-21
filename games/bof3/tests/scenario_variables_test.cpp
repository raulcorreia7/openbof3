#include <bof3/scenario_state.hpp>
#include <bof3/scenario_variables.hpp>
#include <bof3/types.hpp>

#include <array>
#include <doctest/doctest.h>
#include <limits>

namespace {

using bof3::ScenarioVariables;

TEST_CASE("Scenario variables honor the world's size, signed values and independent rules") {
    const ScenarioVariables policy;
    REQUIRE(policy.valid());
    bof3::ScenarioState first;
    first.variables.resize(1025);
    auto second = first;
    CHECK(policy.set(first.variables, 1024, 65535));
    CHECK(policy.advance(first.variables, 1024));
    CHECK(policy.matches(first.variables, 1024, 65536));
    CHECK(policy.matches(second.variables, 1024, 0));
    CHECK_FALSE(policy.matches(first.variables, 1025, 0));
    CHECK_FALSE(policy.set(first.variables, 1025, 1));
    CHECK_FALSE(policy.advance(first.variables, 1025));
    CHECK(policy.set(first.variables, 1024, -2));
    CHECK(policy.advance(first.variables, 1024));
    CHECK(policy.matches(first.variables, 1024, -1));
    constexpr auto max = std::numeric_limits<bof3::i32>::max();
    CHECK(policy.set(first.variables, 1024, max));
    CHECK(policy.advance(first.variables, 1024));
    CHECK(policy.matches(first.variables, 1024, max));
    CHECK_FALSE(policy.advance({}, 0));
}

TEST_CASE("Scenario variable comparisons match every pair of original byte operands") {
    const ScenarioVariables rules;
    std::array<bof3::i32, 4> vars{};
    for (bof3::usize slot = 0; slot < vars.size(); ++slot) {
        for (bof3::i32 value = 0; value < 256; ++value) {
            REQUIRE(rules.set(vars, slot, value));
            for (bof3::i32 expected = 0; expected < 256; ++expected) {
                REQUIRE(rules.matches(vars, slot, expected) == (expected == value));
            }
            REQUIRE(rules.advance(vars, slot));
            CHECK(vars[slot] == value + 1);
            CHECK(static_cast<bof3::u8>(vars[slot]) == static_cast<bof3::u8>(value + 1));
        }
    }
}

TEST_CASE("A custom variable rule can distinguish the addressed slot") {
    ScenarioVariables rules;
    rules.increment = [](bof3::usize slot, bof3::i32) noexcept { return slot == 1 ? 7 : 12; };
    rules.assign = [](bof3::usize, bof3::i32 previous, bof3::i32) noexcept { return previous; };
    rules.equal = [](bof3::usize, bof3::i32 current, bof3::i32 threshold) noexcept { return current >= threshold; };
    REQUIRE(rules.valid());
    std::array<bof3::i32, 2> vars{};
    REQUIRE(rules.advance(vars, 1));
    REQUIRE(rules.set(vars, 1, 21));
    CHECK(vars[1] == 7);
    CHECK(rules.matches(vars, 1, 6));
    rules.equal = nullptr;
    CHECK_FALSE(rules.valid());
}

} // namespace
