#include <bof3/domain/field/actor_effects_policy.hpp>
#include <bof3/types.hpp>

#include <array>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3;
using Effects = ActorEffects;

TEST_CASE("ActorEffects default toss arcs match the pinned retail table") {
    const Effects policy{};
    REQUIRE(policy.valid());
    CHECK(policy.rules.arcs.size() == 3u);
    CHECK(policy.rules.arcs[0].rise == 0x300000);
    CHECK(policy.rules.arcs[0].gravity == 0x80000);
    CHECK(policy.rules.arcs[1].rise == 0x200000);
    CHECK(policy.rules.arcs[1].gravity == 0x80000);
    CHECK(policy.rules.arcs[2].rise == 0x100000);
    CHECK(policy.rules.arcs[2].gravity == 0x80000);
    CHECK(policy.rules.fall_clearance == 0x80);

    Effects missing{};
    missing.toss_launch = nullptr;
    CHECK_FALSE(missing.valid());

    missing = Effects{};
    missing.toss_stage = nullptr;
    CHECK_FALSE(missing.valid());

    missing = Effects{};
    missing.anim_once_stage = nullptr;
    CHECK_FALSE(missing.valid());

    missing = Effects{};
    missing.linked_offset = nullptr;
    CHECK_FALSE(missing.valid());
}

TEST_CASE("ActorEffects toss start orders packed writes and route launch") {
    struct StartEvent {
        bof3::i32 kind;
        bof3::i32 a, b, c;
    };
    struct Context {
        mutable std::vector<StartEvent> log;
        void set_direction(bof3::u32 direction) const { log.push_back({1, static_cast<bof3::i32>(direction), 0, 0}); }
        void select_scene(bof3::u32 record) const { log.push_back({2, static_cast<bof3::i32>(record), 0, 0}); }
        void set_scale_flag(bof3::u32 flag) const { log.push_back({3, static_cast<bof3::i32>(flag), 0, 0}); }
        void set_active_flags(bof3::u32 flags) const { log.push_back({4, static_cast<bof3::i32>(flags), 0, 0}); }
        void set_mirror(bof3::u32 mirror) const { log.push_back({5, static_cast<bof3::i32>(mirror), 0, 0}); }
        void select_script(bof3::u32 script) const { log.push_back({6, static_cast<bof3::i32>(script), 0, 0}); }
        Effects::Position source_position() const {
            log.push_back({7, 0, 0, 0});
            return Effects::Position{0x123400, -0x20000, 0x560000};
        }
        void set_position_x(bof3::i32 x) const { log.push_back({8, x, 0, 0}); }
        void set_position_y(bof3::i32 y) const { log.push_back({9, y, 0, 0}); }
        void set_tint_flags(bof3::u32 flags) const { log.push_back({10, static_cast<bof3::i32>(flags), 0, 0}); }
        void set_position_z(bof3::i32 z) const { log.push_back({11, z, 0, 0}); }
        void set_tint_rgb(bof3::u32 r, bof3::u32 g, bof3::u32 b) const {
            log.push_back({12, static_cast<bof3::i32>(r), static_cast<bof3::i32>(g), static_cast<bof3::i32>(b)});
        }
        void move_route(bof3::u32 mode, bof3::u32 flags, bof3::u32 direction) const {
            log.push_back(
                {13, static_cast<bof3::i32>(mode), static_cast<bof3::i32>(flags), static_cast<bof3::i32>(direction)});
        }
        void launch() const { log.push_back({14, 0, 0, 0}); }
    };
    const Context context;
    Effects::apply_toss_start({0x1Du}, context);

    const std::array<StartEvent, 14> expected{{
        {1, 5, 0, 0},
        {2, 0x18, 0, 0},
        {3, 0, 0, 0},
        {4, 0, 0, 0},
        {5, 0, 0, 0},
        {6, 8, 0, 0},
        {7, 0, 0, 0},
        {8, 0x123400, 0, 0},
        {9, -0x20000, 0, 0},
        {10, 0, 0, 0},
        {11, 0x560000, 0, 0},
        {12, 0, 0, 0},
        {13, 3, 0, 5},
        {14, 0, 0, 0},
    }};
    REQUIRE(context.log.size() == expected.size());
    for (bof3::u32 index = 0; index < expected.size(); ++index) {
        CHECK(context.log[index].kind == expected[index].kind);
        CHECK(context.log[index].a == expected[index].a);
        CHECK(context.log[index].b == expected[index].b);
        CHECK(context.log[index].c == expected[index].c);
    }
}

TEST_CASE("ActorEffects toss launch loads arcs only at ground, offscreen, or mode zero") {
    struct Context {
        struct Result {
            bof3::i32 loads{};
            bof3::i32 vz{}, gravity{}, mode{};
            bof3::i32 x{}, y{}, z{};
            bof3::i32 anims{}, draws{};
        };
        mutable Result result{};
        void load_arc(bof3::i32 vz, bof3::i32 gravity, bof3::u8 mode) const {
            ++result.loads;
            result.vz = vz;
            result.gravity = gravity;
            result.mode = mode;
        }
        void set_position(bof3::i32 x, bof3::i32 y, bof3::i32 z) const {
            result.x = x;
            result.y = y;
            result.z = z;
        }
        void set_vertical_speed(bof3::i32 vz) const { result.vz = vz; }
        void anim_loop() const { ++result.anims; }
        void set_draw_mode() const { ++result.draws; }
    };
    Context context;
    const Effects policy{};

    Effects::TossLaunchState state{};
    state.x = 0x10000;
    state.y = 0x20000;
    state.z = 0x30000;
    state.vx = 0x100;
    state.vy = -0x200;
    state.vz = 7;
    state.gravity = 3;
    state.floor = 3;
    state.step = 1;
    state.mode = 0;
    Effects::apply_toss_launch(policy.rules, state, context);
    CHECK(context.result.loads == 1);
    CHECK(context.result.mode == 1);
    CHECK(context.result.x == 0x10100);
    CHECK(context.result.y == 0x1FE00);
    CHECK(context.result.z == 0x230000);
    CHECK(context.result.vz == 0x180000);

    context.result = {};
    state.z = 0x50000;
    state.floor = 1;
    state.mode = 1;
    state.vz = 0x300000;
    state.gravity = 0x80000;
    Effects::apply_toss_launch(policy.rules, state, context);
    CHECK(context.result.loads == 0);
    CHECK(context.result.z == 0x350000);
    CHECK(context.result.vz == 0x280000);
    CHECK(context.result.anims == 1);
    CHECK(context.result.draws == 1);

    context.result = {};
    state.offscreen = true;
    state.step = 2;
    Effects::apply_toss_launch(policy.rules, state, context);
    CHECK(context.result.loads == 1);
    CHECK(context.result.mode == 2);
    CHECK(context.result.vz == 0x080000);

    context.result = {};
    state.offscreen = false;
    state.mode = 0;
    state.step = 3;
    Effects::apply_toss_launch(policy.rules, state, context);
    CHECK(context.result.loads == 1);
    CHECK(context.result.vz == 0);

    context.result = {};
    state = {};
    state.z = 0x7FFFFFFF;
    state.vz = 1;
    state.mode = 1;
    state.floor = 0;
    Effects::apply_toss_launch(policy.rules, state, context);
    CHECK(context.result.z == static_cast<bof3::i32>(0x80000000u));
}

TEST_CASE("ActorEffects toss fall triggers sound and wraps mode against floor bounds") {
    struct Context {
        struct Result {
            std::vector<bof3::i32> order;
            bof3::i32 z{}, vz{};
            bof3::u32 mode{};
        };
        mutable Result result{};
        void set_mode(bof3::u8 mode) const {
            result.order.push_back(1);
            result.mode = mode;
        }
        void play_sound() const { result.order.push_back(2); }
        Effects::Motion motion() const {
            result.order.push_back(3);
            return Effects::Motion{0x10000, 0x300000, 0x80000};
        }
        void set_position_z(bof3::i32 z) const {
            result.order.push_back(4);
            result.z = z;
        }
        void set_vertical_speed(bof3::i32 vz) const {
            result.order.push_back(5);
            result.vz = vz;
        }
        void anim_loop() const { result.order.push_back(6); }
        void set_draw_mode() const { result.order.push_back(7); }
    };
    Context context;
    const Effects policy{};

    Effects::apply_toss_fall(policy.rules, {0x80, 0, 1, false}, context);
    CHECK(context.result.order == std::vector<bof3::i32>{1, 2, 3, 4, 5, 6, 7});
    CHECK(context.result.mode == 2);
    CHECK(context.result.z == 0x310000);
    CHECK(context.result.vz == 0x280000);

    context.result = {};
    Effects::apply_toss_fall(policy.rules, {0x7F, 0, 1, false}, context);
    CHECK(context.result.order == std::vector<bof3::i32>{3, 4, 5, 6, 7});
    CHECK(context.result.z == 0x310000);

    context.result = {};
    Effects::apply_toss_fall(policy.rules, {-1, 0, 0xFF, false}, context);
    CHECK(context.result.mode == 0);
    CHECK(context.result.order.front() == 1);
    context.result = {};
    Effects::apply_toss_fall(policy.rules, {0, 0, 5, true}, context);
    CHECK(context.result.mode == 6);
    CHECK(context.result.order.front() == 1);
}

TEST_CASE("ActorEffects one-shot animation start selects mirror and script from packed action") {
    struct Event {
        bof3::i32 kind, value;
    };
    struct Context {
        mutable std::vector<Event> log;
        mutable bof3::u32 action{};
        void select_scene(bof3::u32 record) const { log.push_back({1, static_cast<bof3::i32>(record)}); }
        void set_scale_flag(bof3::u32 flag) const { log.push_back({2, static_cast<bof3::i32>(flag)}); }
        void set_active_flags(bof3::u32 flags) const { log.push_back({3, static_cast<bof3::i32>(flags)}); }
        bof3::u32 action_byte() const {
            log.push_back({4, 0});
            return action;
        }
        void set_mirror(bof3::u32 mirror) const { log.push_back({5, static_cast<bof3::i32>(mirror)}); }
        void select_script(bof3::u32 script) const { log.push_back({6, static_cast<bof3::i32>(script)}); }
        void set_mode(bof3::u32 mode) const { log.push_back({7, static_cast<bof3::i32>(mode)}); }
    };
    Context context;
    for (const bof3::u32 action : std::array<bof3::u32, 2>{0x85u, 0x7Eu}) {
        context.log.clear();
        context.action = action;
        Effects::apply_anim_once_start({0x1234u}, context);
        const std::vector<Event> expected{
            {1, 0x1234},
            {2, 1},
            {3, 0},
            {4, 0},
            {5, static_cast<bof3::i32>(action >> 7)},
            {6, static_cast<bof3::i32>(action & 0x7F)},
            {7, 1},
        };
        REQUIRE(context.log.size() == expected.size());
        for (bof3::u32 index = 0; index < expected.size(); ++index) {
            CHECK(context.log[index].kind == expected[index].kind);
            CHECK(context.log[index].value == expected[index].value);
        }
    }
}

TEST_CASE("ActorEffects one-shot animation play counts down and checks the low script cursor") {
    struct Context {
        struct Result {
            std::vector<bof3::i32> order;
            bof3::u32 timer{};
            bof3::i32 modes{};
            bof3::i32 grid{};
        };
        mutable Result result;
        mutable bof3::u32 step_result{};
        mutable bof3::u32 timer_value{};
        bof3::u8 option_flags{};
        bof3::u8 script_cursor{};
        bof3::u32 step_once() const { return step_result; }
        bof3::u32 timer() const { return timer_value; }
        void set_timer(bof3::u32 timer) const {
            result.order.push_back(1);
            result.timer = timer;
        }
        void set_mode(bof3::u32) const {
            result.order.push_back(2);
            ++result.modes;
        }
        Effects::AnimOncePlayStatus status() const { return Effects::AnimOncePlayStatus{option_flags, script_cursor}; }
        void add_grid_actor() const {
            result.order.push_back(3);
            ++result.grid;
        }
    };
    Context context;

    context.step_result = 0;
    context.timer_value = 5;
    context.option_flags = 4;
    context.script_cursor = 4;
    Effects::apply_anim_once_play(context);
    CHECK(context.result.order == std::vector<bof3::i32>{2, 3});
    CHECK(context.result.modes == 1);
    CHECK(context.result.grid == 1);

    context.result = {};
    context.step_result = 1;
    context.timer_value = 1;
    context.option_flags = 9;
    context.script_cursor = 9;
    Effects::apply_anim_once_play(context);
    CHECK(context.result.order == std::vector<bof3::i32>{1, 2, 2, 3});
    CHECK(context.result.timer == 0);
    CHECK(context.result.modes == 2);

    context.result = {};
    context.timer_value = 0;
    context.option_flags = 0;
    context.script_cursor = 0;
    Effects::apply_anim_once_play(context);
    CHECK(context.result.order == std::vector<bof3::i32>{1, 3});
    CHECK(context.result.timer == 255);
    CHECK(context.result.modes == 0);
}

TEST_CASE("ActorEffects deep dispatch maps modes to typed stages and ignores unknown modes") {
    const Effects policy{};
    CHECK(policy.toss_stage(0u) == Effects::TossStage::Start);
    CHECK(policy.toss_stage(1u) == Effects::TossStage::Launch);
    CHECK(policy.toss_stage(2u) == Effects::TossStage::Fall);
    CHECK(policy.toss_stage(3u) == Effects::TossStage::ClearSelf);
    CHECK(policy.toss_stage(4u) == Effects::TossStage::None);
    CHECK(policy.toss_stage(0xFFu) == Effects::TossStage::None);

    CHECK(policy.anim_once_stage(0u) == Effects::AnimOnceStage::Start);
    CHECK(policy.anim_once_stage(1u) == Effects::AnimOnceStage::Play);
    CHECK(policy.anim_once_stage(2u) == Effects::AnimOnceStage::ClearSelf);
    CHECK(policy.anim_once_stage(3u) == Effects::AnimOnceStage::None);
    CHECK(policy.anim_once_stage(0xFFu) == Effects::AnimOnceStage::None);
}

TEST_CASE("ActorEffects linked offset writes visible offsets and clears when the linked slot is free") {
    const Effects policy{};
    Effects::LinkedOffsetState state{};
    state.index = 4;
    state.slot_count = 34;
    state.hidden = false;
    state.screen_x = 0xFFF0;
    state.screen_y = -0x20;
    state.draw_layer = 7;
    state.target_screen_x = 0x0020;
    state.target_screen_y = 0x0010;
    state.target_draw_layer = 1;
    state.target_flags = 0x01;

    const auto visible = policy.linked_offset(state);
    CHECK(visible.write);
    CHECK(visible.screen_x == 0x0010);
    CHECK(visible.screen_y == -0x10);
    CHECK(visible.draw_layer == 7);
    CHECK_FALSE(visible.clear_self);

    state.hidden = true;
    const auto hidden = policy.linked_offset(state);
    CHECK_FALSE(hidden.write);
    CHECK_FALSE(hidden.clear_self);

    state.hidden = false;
    state.target_flags = 0xFE;
    const auto free_target = policy.linked_offset(state);
    CHECK(free_target.write);
    CHECK(free_target.screen_x == 0x0010);
    CHECK(free_target.clear_self);

    state.hidden = true;
    const auto hidden_free = policy.linked_offset(state);
    CHECK_FALSE(hidden_free.write);
    CHECK(hidden_free.clear_self);

    state.hidden = false;
    state.target_flags = 0x01;
    state.target_screen_x = 0xFFFF;
    state.screen_x = 0x0002;
    state.target_screen_y = 0x7FFF;
    state.screen_y = 1;
    const auto wrapped = policy.linked_offset(state);
    CHECK(wrapped.write);
    CHECK(wrapped.screen_x == 0x0001);
    CHECK(wrapped.screen_y == -32768);

    state.index = 34;
    state.target_flags = 0;
    const auto absent = policy.linked_offset(state);
    CHECK_FALSE(absent.write);
    CHECK_FALSE(absent.clear_self);

    state.index = 33;
    const auto last_slot = policy.linked_offset(state);
    CHECK(last_slot.write);
    CHECK(last_slot.clear_self);
}

} // namespace
