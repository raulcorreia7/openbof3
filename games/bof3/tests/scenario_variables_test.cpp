#include <bof3/scenario_state.hpp>
#include <bof3/scenario_variables.hpp>

#include <array>
#include <cstdint>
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
    constexpr auto max = std::numeric_limits<std::int32_t>::max();
    CHECK(policy.set(first.variables, 1024, max));
    CHECK(policy.advance(first.variables, 1024));
    CHECK(policy.matches(first.variables, 1024, max));
    CHECK_FALSE(policy.advance({}, 0));
}

TEST_CASE("Scenario variable comparisons match every pair of original byte operands") {
    const ScenarioVariables rules;
    std::array<std::int32_t, 4> vars{};
    for (std::size_t slot = 0; slot < vars.size(); ++slot) {
        for (int value = 0; value < 256; ++value) {
            REQUIRE(rules.set(vars, slot, value));
            for (int expected = 0; expected < 256; ++expected) {
                REQUIRE(rules.matches(vars, slot, expected) == (expected == value));
            }
            REQUIRE(rules.advance(vars, slot));
            CHECK(vars[slot] == value + 1);
            CHECK(static_cast<std::uint8_t>(vars[slot]) == static_cast<std::uint8_t>(value + 1));
        }
    }
}

TEST_CASE("A custom variable rule can distinguish the addressed slot") {
    ScenarioVariables rules;
    rules.increment = [](std::size_t slot, std::int32_t) noexcept { return slot == 1 ? 7 : 12; };
    rules.assign = [](std::size_t, std::int32_t previous, std::int32_t) noexcept { return previous; };
    rules.equal = [](std::size_t, std::int32_t current, std::int32_t threshold) noexcept {
        return current >= threshold;
    };
    REQUIRE(rules.valid());
    std::array<std::int32_t, 2> vars{};
    REQUIRE(rules.advance(vars, 1));
    REQUIRE(rules.set(vars, 1, 21));
    CHECK(vars[1] == 7);
    CHECK(rules.matches(vars, 1, 6));
    rules.equal = nullptr;
    CHECK_FALSE(rules.valid());
}

} // namespace
