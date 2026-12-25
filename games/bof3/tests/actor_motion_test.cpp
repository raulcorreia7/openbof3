#include <bof3/systems/field/actor_motion.hpp>
#include <bof3/assets/schema/types.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;

struct VelocityCase {
    bof3::i32 x, y, velocity_x, velocity_y, expected_x, expected_y;
};

TEST_CASE("ActorMotion applies retail velocity integration and fixed-point grid boundaries") {
    const ActorMotion motion{};
    REQUIRE(motion.Valid());

    // Expected values follow the pinned Actor_ApplyVelocity: integrate only
    // positive velocities, wrap the 32-bit word, then mask both axes by -0x8000.
    const VelocityCase cases[] = {
        {0, 0, 0, 0, 0, 0},
        {1, -1, 0, 0, 0, -32768},
        {0x00012345, 0x00054321, 0, 0, 0x00010000, 0x00050000},
        {0x00010000, 0x00020000, 1, 2, 0x00010000, 0x00020000},
        {0x00007FFF, 0x00017FFF, 2, 2, 0x00008000, 0x00018000},
        {0x00008000, -0x8000, 0x00007FFF, 0x00008000, 0x00008000, 0},
        {-0x8000, -0x8001, 1, 0, -0x8000, -0x10000},
        {0, 0, -1, -0x00010000, 0, 0},
        {0x7FFFFFFF, 0x7FFFFFFF, 1, 1, static_cast<bof3::i32>(0x80000000u), static_cast<bof3::i32>(0x80000000u)},
        {static_cast<bof3::i32>(0x80000000u), 0, 1, 1, static_cast<bof3::i32>(0x80000000u), 0},
        {0x7FFF8000, 0x00007FFF, 0x00008000, 0x00010000, static_cast<bof3::i32>(0x80000000u), 0x00010000},
    };
    for (const auto& item : cases) {
        const auto result = motion.apply_velocity({item.x, item.y}, item.velocity_x, item.velocity_y);
        CHECK(result.x == item.expected_x);
        CHECK(result.y == item.expected_y);
    }
}

TEST_CASE("ActorMotion reset clears the work record and current actor independently") {
    const ActorMotion motion{};

    ActorMotion::ResetState state{};
    state.self = {7, 9, 0x45, 0xAB, 0xCD, 0x12345678, -0x12345678, 0x7FFFFFFF, -0x7FFFFFFF, 0x01020304};
    state.current = {0x41, 0x77, 0x55, 0x33, 0x02, 0xEE, 0xBEEF, 0xCAFE};

    const auto reset = motion.reset(state);
    CHECK(reset.self.var0 == 0);
    CHECK(reset.self.var1 == 0);
    CHECK(reset.self.active_flags == 0);
    CHECK(reset.self.counter == 0);
    CHECK(reset.self.timer == 0);
    CHECK(reset.self.scale_x == 0x10000);
    CHECK(reset.self.scale_y == 0x10000);
    CHECK(reset.self.angle_x == 0);
    CHECK(reset.self.angle_y == 0);
    CHECK(reset.self.angle_z == 0);
    CHECK(reset.current.interaction_flags == 0);
    CHECK(reset.current.timer_75 == 0);
    CHECK(reset.current.script_count == 0);
    CHECK(reset.current.target_direction == 0);
    CHECK(reset.current.callback_index == 0xFF);
    CHECK(reset.current.move_timer == 0);
    CHECK(reset.current.script_cursor == 0);
    CHECK(reset.current.roll_90 == 0);

    // Default policies are per-instance values; a world can replace either rule.
    ActorMotion custom{};
    custom.apply_velocity = [](ActorMotion::Point point, bof3::i32, bof3::i32) noexcept {
        point.x = 11;
        point.y = -22;
        return point;
    };
    custom.reset = [](ActorMotion::ResetState) noexcept {
        ActorMotion::ResetState value{};
        value.self.counter = 0x5A;
        value.current.callback_index = 3;
        return value;
    };
    CHECK(custom.Valid());
    CHECK(motion.Valid());
    const auto custom_point = custom.apply_velocity({1, 2}, 3, 4);
    CHECK(custom_point == ActorMotion::Point{11, -22});
    const auto vanilla_point = motion.apply_velocity({1, 2}, 0x8000, 0x8000);
    CHECK(vanilla_point == ActorMotion::Point{0x8000, 0x8000});
    CHECK(custom.reset(state).self.counter == 0x5A);
    CHECK(custom.reset(state).current.callback_index == 3);
    CHECK(motion.reset(state).self.counter == 0);
    CHECK(motion.reset(state).current.callback_index == 0xFF);

    ActorMotion invalid{};
    invalid.apply_velocity = nullptr;
    CHECK_FALSE(invalid.Valid());
    invalid = ActorMotion{};
    invalid.reset = nullptr;
    CHECK_FALSE(invalid.Valid());
}

} // namespace
