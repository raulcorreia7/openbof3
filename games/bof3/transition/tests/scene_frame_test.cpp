#include <bof3/types.hpp>

#include "../scene_frame.hpp"

#include <doctest/doctest.h>
#include <limits>

namespace {

using namespace bof3::transition;

TEST_CASE("Suspended scripts retain their machine address while values belong to the current world") {
    SessionSceneFrame window{};
    window.cursor.pad_0A[5] = 0x57;
    bof3::ScenarioState first{-1, 0x80, 8, 255, -4, 17, 61820, 200, {1, 2, 3, 4, 500000}};
    auto second = first;
    REQUIRE(begin_scene_frame(window, first));
    const auto* const suspended = &window.variables.bytes[2];
    CHECK(*suspended == 3);
    window.cursor.timer = 123;
    window.cursor.step = 118;
    window.variables.bytes[2] = 255;
    REQUIRE(end_scene_frame(first, window));
    CHECK(first.variables[2] == 255);
    CHECK(first.variables.back() == 500000);
    CHECK(first.step == 118);
    CHECK(first.timer == 123);
    CHECK(first.scenario_id == -1);
    CHECK(first.staged_actor_slot == 255);
    REQUIRE(begin_scene_frame(window, second));
    CHECK(suspended == &window.variables.bytes[2]);
    CHECK(*suspended == 3);
    CHECK(window.cursor.timer == 61820);
    CHECK(window.cursor.pad_0A[5] == 0x57);
    auto restored = first;
    REQUIRE(end_scene_frame(restored, window));
    CHECK(restored == second);
    REQUIRE(begin_scene_frame(window, first));
    CHECK(*suspended == 255);
}

TEST_CASE("An unrepresentable world leaves the machine's previous scene untouched") {
    SessionSceneFrame window{};
    bof3::ScenarioState state{};
    CHECK_FALSE(begin_scene_frame(window, state));
    CHECK_FALSE(end_scene_frame(state, window));
    state.variables.resize(script_slots);
    window.cursor.step = 42;
    window.variables.bytes[0] = 121;
    const auto reject = [&](const bof3::ScenarioState& invalid) {
        CHECK_FALSE(begin_scene_frame(window, invalid));
        CHECK(window.cursor.step == 42);
        CHECK(window.variables.bytes[0] == 121);
    };
    state.variables.back() = -1;
    reject(state);
    state.variables.back() = 256;
    reject(state);
    state.variables.back() = 255;
    state.scenario_id = 128;
    reject(state);
    state.scenario_id = -128;
    state.step = -129;
    reject(state);
    state.step = -128;
    state.last_encounter_steps = 65536;
    reject(state);
    state.last_encounter_steps = 65535;
    state.timer = std::numeric_limits<bof3::u32>::max();
    reject(state);
    state.timer = 65535;
    REQUIRE(begin_scene_frame(window, state));
    auto result = state;
    REQUIRE(end_scene_frame(result, window));
    CHECK(result == state);
}

} // namespace
