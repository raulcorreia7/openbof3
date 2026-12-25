#include <bof3/systems/field/actor_turn.hpp>
#include <bof3/assets/schema/types.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("Turn ramps share scripted and terrain motion without sharing state across actors") {
    TurnRamps ramps;
    ramps.slots.resize(513);
    ActorTurn rules;
    auto& ramp = ramps.slots.back();
    ramp.flags = 3;
    ramps.Start(512, 1, 2, {-15, 20, 42});
    auto first = ramps.Advance(512, rules);
    CHECK(first.x == -15);
    CHECK(first.y == 20);
    CHECK(first.z == 42);
    CHECK(ramps.Moving(512));
    auto second = ramps.Advance(512, rules);
    CHECK(second.x == 0);
    CHECK(second.y == 0);
    CHECK(second.z == 42);
    CHECK_FALSE(ramps.Moving(512));
    CHECK(ramp.flags == 3);
    CHECK_FALSE(ramps.Moving(0));
    ramps.Start(512, 1, 255, {1, 2, 3});
    CHECK_FALSE(ramps.Moving(512));
    CHECK(ramp.frames_z == -1);
    ramps.Start(513, 1, 2, {1, 2, 3});
    CHECK(ramps.Advance(513, rules).x == 0);
    CHECK(ramps.slots.size() == 513);
}

bof3::i8 WrappedDecrement(bof3::i8 value) noexcept {
    return static_cast<bof3::i8>(static_cast<bof3::u8>(static_cast<bof3::u8>(value) - 1u));
}

TEST_CASE("ActorTurn clears only the ramp counters and flags") {
    ActorTurn rules{};
    REQUIRE(rules.Valid());

    ActorTurn::Ramp ramp{};
    ramp.flags = 0xFF;
    ramp.frames_xy = -128;
    ramp.frames_z = 127;
    ramp.unk_03 = 0xA5;
    ramp.delta = {0x1234, -0x5678, 0x7FFF};

    const auto cleared = rules.clear(ramp);
    CHECK(cleared.flags == 0);
    CHECK(cleared.frames_xy == 0);
    CHECK(cleared.frames_z == 0);
    CHECK(cleared.unk_03 == 0);
    CHECK(cleared.delta.x == 0x1234);
    CHECK(cleared.delta.y == -0x5678);
    CHECK(cleared.delta.z == 0x7FFF);

    // The input ramp is unchanged by the pure decision.
    CHECK(ramp.flags == 0xFF);
    CHECK(ramp.frames_xy == -128);
    CHECK(ramp.frames_z == 127);
    CHECK(ramp.unk_03 == 0xA5);
}

TEST_CASE("ActorTurn ramp activation matches the retail turn mode only") {
    ActorTurn rules{};
    CHECK(rules.ramp_active(0x0A));
    for (bof3::u32 mode = 0; mode < 256; ++mode) CHECK(rules.ramp_active(mode) == (mode == 0x0A));
}

TEST_CASE("ActorTurn ramp step decrements each active frame count with 8-bit wrap in order") {
    ActorTurn rules{};

    ActorTurn::Ramp both{};
    both.flags = 3;
    both.frames_xy = 1;
    both.frames_z = 2;
    both.unk_03 = 9;
    both.delta = {4, -5, 6};
    const auto both_step = rules.step(both);
    CHECK(both_step.step_xy);
    CHECK(both_step.step_z);
    CHECK(both_step.ramp.frames_xy == 0);
    CHECK(both_step.ramp.frames_z == 1);
    CHECK(both_step.ramp.flags == 3);
    CHECK(both_step.ramp.unk_03 == 9);
    CHECK(both_step.ramp.delta.x == 4);
    CHECK(both_step.ramp.delta.y == -5);
    CHECK(both_step.ramp.delta.z == 6);
    // Input remains untouched.
    CHECK(both.frames_xy == 1);
    CHECK(both.frames_z == 2);

    ActorTurn::Ramp neither = both;
    neither.frames_xy = 0;
    neither.frames_z = 0;
    const auto neither_step = rules.step(neither);
    CHECK_FALSE(neither_step.step_xy);
    CHECK_FALSE(neither_step.step_z);
    CHECK(neither_step.ramp.frames_xy == 0);
    CHECK(neither_step.ramp.frames_z == 0);

    ActorTurn::Ramp x_only = both;
    x_only.frames_z = 0;
    const auto x_step = rules.step(x_only);
    CHECK(x_step.step_xy);
    CHECK_FALSE(x_step.step_z);
    CHECK(x_step.ramp.frames_xy == 0);
    CHECK(x_step.ramp.frames_z == 0);

    ActorTurn::Ramp z_only = both;
    z_only.frames_xy = 0;
    const auto z_step = rules.step(z_only);
    CHECK_FALSE(z_step.step_xy);
    CHECK(z_step.step_z);
    CHECK(z_step.ramp.frames_xy == 0);
    CHECK(z_step.ramp.frames_z == 1);

    // Every signed byte value matches the original s8 decrement path.
    for (bof3::i32 value = -128; value <= 127; ++value) {
        ActorTurn::Ramp ramp{};
        ramp.frames_xy = static_cast<bof3::i8>(value);
        ramp.frames_z = static_cast<bof3::i8>(value);
        const auto result = rules.step(ramp);
        const auto expected = value == 0 ? bof3::i8{0} : WrappedDecrement(static_cast<bof3::i8>(value));
        CHECK(result.step_xy == (value != 0));
        CHECK(result.step_z == (value != 0));
        CHECK(result.ramp.frames_xy == expected);
        CHECK(result.ramp.frames_z == expected);
    }

    // Boundary pair: one active and one exhausted count.
    ActorTurn::Ramp boundary{};
    boundary.frames_xy = -128;
    boundary.frames_z = 0;
    const auto boundary_step = rules.step(boundary);
    CHECK(boundary_step.step_xy);
    CHECK_FALSE(boundary_step.step_z);
    CHECK(boundary_step.ramp.frames_xy == 127);
    CHECK(boundary_step.ramp.frames_z == 0);
}

TEST_CASE("ActorTurn random turn matches the original facing comparison over all byte directions and rolls") {
    ActorTurn rules{};
    for (bof3::u32 direction = 0; direction < 256; ++direction) {
        for (bof3::u32 roll = 0; roll < 256; ++roll) {
            const bof3::u32 facing = direction & 0x7u;
            const bof3::u32 next = (roll & 0x7u) | 0x1u;
            const bool changed = facing != next;
            const bof3::u32 expected = changed ? next : direction;
            const auto result = rules.random(direction, roll);
            CHECK(result.changed == changed);
            CHECK(result.direction == expected);
        }
    }

    // High bits survive when the current odd/even facing already matches.
    const auto unchanged = rules.random(9u, 0u);
    CHECK_FALSE(unchanged.changed);
    CHECK(unchanged.direction == 9u);
    const auto changed = rules.random(8u, 0u);
    CHECK(changed.changed);
    CHECK(changed.direction == 1u);
    CHECK(rules.random(0u, 2u).direction == 3u);
    CHECK(rules.random(7u, 6u).direction == 7u);
    CHECK_FALSE(rules.random(7u, 6u).changed);
}

TEST_CASE("ActorTurn callbacks are independently replaceable per world and invalid when null") {
    ActorTurn vanilla{};
    ActorTurn custom{};

    custom.ramp_active = [](bof3::u32 mode) noexcept { return mode == 3u; };
    custom.clear = [](ActorTurn::Ramp ramp) noexcept {
        ramp.flags = 7;
        ramp.frames_xy = 42;
        return ramp;
    };
    custom.step = [](ActorTurn::Ramp ramp) noexcept {
        ramp.frames_z = static_cast<bof3::i8>(ramp.frames_z - 2);
        return ActorTurn::RampStep{ramp, true, true};
    };
    custom.random = [](bof3::u32 direction, bof3::u32 roll) noexcept {
        return ActorTurn::Turn{(direction + roll) & 0xFFu, true};
    };

    ActorTurn::Ramp ramp{};
    ramp.frames_xy = 5;
    ramp.frames_z = 10;
    CHECK(custom.ramp_active(3u));
    CHECK_FALSE(vanilla.ramp_active(3u));
    CHECK(custom.clear(ramp).frames_xy == 42);
    CHECK(custom.clear(ramp).flags == 7);
    CHECK(vanilla.clear(ramp).flags == 0);
    CHECK(custom.step(ramp).ramp.frames_z == 8);
    CHECK(custom.random(4u, 2u).direction == 6u);
    CHECK(vanilla.random(4u, 2u).direction == 3u);

    custom.ramp_active = nullptr;
    CHECK_FALSE(custom.Valid());
    CHECK(vanilla.Valid());
    custom.ramp_active = vanilla.ramp_active;
    custom.clear = nullptr;
    CHECK_FALSE(custom.Valid());
    custom.clear = vanilla.clear;
    custom.step = nullptr;
    CHECK_FALSE(custom.Valid());
    custom.step = vanilla.step;
    custom.random = nullptr;
    CHECK_FALSE(custom.Valid());
}

} // namespace
