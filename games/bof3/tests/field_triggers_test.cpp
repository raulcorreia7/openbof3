#include <bof3/field_story.hpp>
#include <bof3/field_triggers.hpp>
#include <bof3/trigger_axis.hpp>
#include <bof3/types.hpp>

#include <doctest/doctest.h>
#include <limits>

namespace {

using namespace bof3;

TEST_CASE("FieldStory evaluates every chapter, flag, variable, room, leader and scene selector") {
    FieldStory story;
    story.chapter = 3;
    story.scene = 7;
    story.leader = 5;

    CHECK(story.test(0x0003, 0, 0));
    CHECK_FALSE(story.test(0x0004, 0, 0));
    story.chapter.reset();
    CHECK(story.test(0x0002, 2, 0));
    CHECK_FALSE(story.test(0x0002, 3, 0));

    story = {};
    story.chapter = 3;
    story.conditions = {FieldStory::local_flag(3, 5), FieldStory::local_flag(4, 1)};
    CHECK(story.test(0x0205, 0, 0));
    CHECK_FALSE(story.test(0x0206, 0, 0));
    CHECK(story.test(FieldStory::local_flag(3, 5), 0, 0));
    CHECK(story.test(FieldStory::local_flag(4, 1), 0, 0));
    CHECK_FALSE(story.test(FieldStory::local_flag(4, 2), 0, 0));

    story = {};
    story.script_vars = {5, -2, 256, 0};
    CHECK(story.test(0x0305, 0, 0));
    CHECK_FALSE(story.test(0x0304, 0, 0));
    CHECK_FALSE(story.test(0x0300, 0, 0));
    CHECK_FALSE(story.test(0x0500, 0, 0));
    CHECK(story.test(0x0600, 0, 0));
    story.script_vars[1] = 211;
    CHECK(story.test(0x04d3, 0, 0));
    CHECK_FALSE(story.test(0x0400, 0, 0));

    story.conditions = {0x0305};
    story.script_vars[0] = 0;
    CHECK(story.test(0x0305, 0, 0));
    CHECK_FALSE(story.test(0x0300, 0, 0));

    story = {};
    story.scene = 7;
    CHECK(story.test(0x0707, 0, 0));
    CHECK_FALSE(story.test(0x0708, 0, 0));
    CHECK(story.test(0x0802, 0, 2));
    CHECK_FALSE(story.test(0x0802, 0, 3));

    story.conditions = {0x0901};
    CHECK(story.test(0x0901, 0, 0));
    CHECK_FALSE(story.test(0x0900, 0, 0));
    CHECK_FALSE(story.test(0x0902, 0, 0));
    story.conditions.clear();
    CHECK_FALSE(story.test(0x0901, 0, 0));
    CHECK(story.test(0x0900, 0, 0));
    CHECK(story.test(0x0902, 0, 0));

    story.leader = 5;
    CHECK(story.test(0x0b05, 0, 0));
    CHECK_FALSE(story.test(0x0b06, 0, 0));
    story.leader.reset();
    story.conditions = {0x0b05};
    CHECK(story.test(0x0b05, 0, 0));
    CHECK_FALSE(story.test(0x0b06, 0, 0));

    story.chapter = 3;
    CHECK(story.test(0x0e03, 0, 0));
    CHECK_FALSE(story.test(0x0e02, 0, 0));
    CHECK(story.test(0x0e04, 0, 0));
    story.chapter.reset();
    CHECK(story.test(0x0e02, 2, 0));
    CHECK_FALSE(story.test(0x0e02, 3, 0));

    story.conditions = {0x0c07};
    CHECK(story.test(0x0c07, 0, 0));
    CHECK_FALSE(story.test(0x0c06, 0, 0));
}

TEST_CASE("FieldStory script variable updates saturate and progress tracks visible state") {
    FieldStory first;
    first.chapter = 2;
    first.scene = 4;
    first.step = 6;
    first.scenario = 1;
    first.conditions = {FieldStory::local_flag(1, 2)};
    first.set_script_var(2, 4);
    FieldStory second = first;
    CHECK(first.same_progress(second));

    second.room = 7;
    second.leader = 9;
    CHECK(first.same_progress(second));
    CHECK_FALSE(first == second);
    second.conditions = {FieldStory::local_flag(1, 2), 0x0203};
    CHECK_FALSE(first.same_progress(second));
    second.conditions = first.conditions;
    second.script_vars[2] = 5;
    CHECK_FALSE(first.same_progress(second));

    first.set_script_var(4, 99);
    first.inc_script_var(4, 5);
    CHECK(first.script_vars[3] == 0);
    first.set_script_var(3, std::numeric_limits<i32>::max());
    first.inc_script_var(3);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::max());
    first.inc_script_var(3, 50);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::max());
    first.set_script_var(3, std::numeric_limits<i32>::min());
    first.inc_script_var(3, -1);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::min());
    first.set_script_var(1, 8);
    first.inc_script_var(1, -3);
    CHECK(first.script_vars[1] == 5);
}

TEST_CASE("FieldGuard requires every enclosing clause and negates alternatives") {
    FieldStory story;
    story.chapter = 2;
    story.conditions = {FieldStory::local_flag(2, 4)};
    FieldGuard guard;
    guard.clauses.push_back({{0x0002, 0x0003}});
    CHECK(guard.matches(story, 0, 0));
    guard.clauses.push_back({{FieldStory::local_flag(2, 4)}, true});
    CHECK_FALSE(guard.matches(story, 0, 0));
    story.conditions.clear();
    CHECK(guard.matches(story, 0, 0));
    guard.clauses.back().negate = false;
    CHECK_FALSE(guard.matches(story, 0, 0));
}

TEST_CASE("chapter_flag_mask reads the requested chapter independently of the active chapter") {
    FieldStory story;
    story.chapter = 1;
    story.conditions = {FieldStory::local_flag(1, 3), FieldStory::local_flag(2, 5), static_cast<u16>(0x0200u | 63u)};
    CHECK(chapter_flag_mask(story, 1) == ((u64{1} << 3u) | (u64{1} << 63u)));
    CHECK(chapter_flag_mask(story, 2) == ((u64{1} << 5u) | (u64{1} << 63u)));
    CHECK(chapter_flag_mask(story, 4) == (u64{1} << 63u));
    story.chapter.reset();
    CHECK(chapter_flag_mask(story, 2) == ((u64{1} << 5u) | (u64{1} << 63u)));
}

TEST_CASE("FieldTrigger matches flags, party, variable, leader, facing, extra rules and ceiling") {
    FieldTrigger trigger;
    trigger.required_flags = (u64{1} << 2u) | (u64{1} << 3u);
    trigger.forbidden_flags = u64{1} << 4u;
    trigger.required_room = 2;
    trigger.required_party_size = 4;
    trigger.required_script_var1 = 7;
    trigger.required_leader = 5;
    trigger.forbidden_leader = 1;
    trigger.facing_mask = static_cast<u8>((1u << 1u) | (1u << 3u));
    trigger.extra = TriggerExtraRule::RequireEventFlags5And6;
    trigger.max_z = 512.0f;
    trigger.x = AxisRange::closed(10.0f, 12.0f);
    trigger.y = AxisRange::exact_or(3.5f, 4.0f);

    TriggerContext ctx;
    ctx.flags = trigger.required_flags;
    ctx.room = 2;
    ctx.party_size = 4;
    ctx.script_var1 = 0x107;
    ctx.leader_id = 5;
    ctx.facing = 3;
    ctx.event_flags = (u64{1} << 5u) | (u64{1} << 6u);
    ctx.z = 512.0f;
    CHECK(trigger.matches({10.0f, 3.5f}, ctx));
    CHECK(trigger.matches({12.0f, 4.0f}, ctx));

    auto mismatch = ctx;
    mismatch.flags &= ~(u64{1} << 2u);
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.flags |= u64{1} << 4u;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.room = 3;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.party_size = 3;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.script_var1 = 0x207;
    CHECK(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch.script_var1 = 8;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.leader_id = 1;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.facing = 2;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.event_flags = u64{1} << 5u;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.z = 512.001f;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    mismatch = ctx;
    mismatch.z = -1.0f;
    CHECK_FALSE(trigger.matches({10.0f, 3.5f}, mismatch));
    CHECK_FALSE(trigger.matches({12.5f, 3.5f}, ctx));
    CHECK_FALSE(trigger.matches({10.0f, 4.5f}, ctx));

    TriggerContext garr;
    trigger = {};
    trigger.extra = TriggerExtraRule::RequireNoGarr;
    garr.has_garr = true;
    CHECK_FALSE(trigger.matches({1.0f, 1.0f}, garr));
    garr.has_garr = false;
    CHECK(trigger.matches({1.0f, 1.0f}, garr));
    trigger.extra = TriggerExtraRule::RequireCurrentStepNot8;
    garr.current_step = 8;
    CHECK_FALSE(trigger.matches({1.0f, 1.0f}, garr));
    garr.current_step = 7;
    CHECK(trigger.matches({1.0f, 1.0f}, garr));
}

TEST_CASE("Trigger table preserves door, switch and puzzle effects") {
    TriggerContext ctx;
    ctx.flags = u64{1} << 3u;
    ctx.facing = 7;
    const auto door = evaluate_trigger_point(1u, 8u, TriggerPhase::CellInteract, {50.0f, 22.0f}, ctx);
    CHECK(door.scene == 5u);
    CHECK(door.blocks_step);
    CHECK(door.script_active);

    ctx = {};
    ctx.facing = 7;
    ctx.flags = u64{1} << 6u;
    const auto lever = evaluate_trigger_point(5u, 52u, TriggerPhase::CellInteract, {0x84, 0x10}, ctx);
    CHECK(lever.sub_step == 1u);
    CHECK(lever.event_flag == 0x26u);
    CHECK(lever.blocks_step);
    CHECK(lever.script_active);

    ctx = {};
    ctx.room = 2;
    ctx.facing = 6;
    ctx.flags = u64{1} << 0x18u;
    ctx.leader_id = 8;
    const auto dragon = evaluate_trigger_point(13u, 144u, TriggerPhase::Step, {37.5f, 30.0f}, ctx);
    CHECK(dragon.setup_party == 4u);
    CHECK(dragon.script_var0 == 1u);
    CHECK(dragon.blocks_step);
    CHECK(dragon.script_active);

    ctx = {};
    ctx.facing = 3;
    ctx.flags = u64{1} << 1u;
    CHECK(evaluate_trigger_point(12u, 134u, TriggerPhase::Step, {47.0f, 41.5f}, ctx).scene == 9u);

    // Momo's Tower floor switch and return-point hooks keep the caller's position.
    ctx = {};
    ctx.facing = 3;
    const auto floor = evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {88.0f, 20.0f}, ctx);
    CHECK(floor.scene == 1u);
    CHECK(floor.sub_step == 1u);
    CHECK(floor.set_flag == 2u);
    CHECK(floor.blocks_step);
    CHECK(floor.script_active);
    CHECK(evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {88.0f, 19.5f}, ctx).scene == 1u);
    CHECK_FALSE(evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {88.0f, 22.0f}, ctx).active());

    ctx.flags = u64{1} << 2u;
    const auto return_hall = evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {88.0f, 15.0f}, ctx);
    CHECK(return_hall.scene == 1u);
    CHECK(return_hall.message_id == 2u);
    CHECK(return_hall.blocks_step);
    CHECK(return_hall.script_active);
    const auto return_room = evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {77.5f, 25.0f}, ctx);
    CHECK(return_room.message_id == 3u);
    CHECK(return_room.blocks_step);
    CHECK(return_room.script_active);
    CHECK_FALSE(evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {77.0f, 25.0f}, ctx).active());

    ctx.flags = (u64{1} << 2u) | (u64{1} << 3u);
    const auto upper = evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {32.0f, 36.5f}, ctx);
    CHECK(upper.scene == 1u);
    CHECK(upper.message_id == 38u);
    CHECK(upper.blocks_step);
    CHECK(upper.script_active);
    ctx.flags |= u64{1} << 7u;
    CHECK_FALSE(evaluate_trigger_point(4u, 40u, TriggerPhase::Step, {32.0f, 36.5f}, ctx).active());

    ctx = {};
    ctx.facing = 5;
    const auto rocket = evaluate_trigger_point(4u, 48u, TriggerPhase::CellInteract, {0x83, 6}, ctx);
    CHECK(rocket.scene == 2u);
    CHECK(rocket.blocks_step);
    CHECK(rocket.script_active);
    CHECK_FALSE(evaluate_trigger_point(4u, 48u, TriggerPhase::CellInteract, {0x85, 6}, ctx).active());
}

TEST_CASE("Momo Tower movement and cell probes preserve live coordinates") {
    engine::sim::SimWorld world;
    spawn_area_triggers(world, 4u, 40u);
    TriggerContext ctx;
    ctx.facing = 3;

    const auto floor = probe_field_triggers(world, {86.5f, 20.0f}, {88.0f, 20.0f}, ctx);
    REQUIRE(floor);
    CHECK(floor->effect.scene == 1u);
    CHECK(floor->effect.set_flag == 2u);
    CHECK(floor->effect.blocks_step);
    CHECK(floor->position.x == 87.0f);
    CHECK(floor->position.y == 20.0f);

    ctx.flags = u64{1} << 2u;
    const auto hall = probe_field_triggers(world, {88.0f, 10.5f}, {88.0f, 12.5f}, ctx);
    REQUIRE(hall);
    CHECK(hall->effect.message_id == 2u);
    CHECK(hall->effect.blocks_step);
    CHECK(hall->position.x == 88.0f);
    CHECK(hall->position.y == 11.0f);

    spawn_area_triggers(world, 4u, 48u);
    ctx = {};
    ctx.facing = 5;
    const auto cell = probe_cell_triggers(world, 0x83u, 6u, ctx);
    REQUIRE(cell);
    CHECK(cell->scene == 2u);
    CHECK(cell->blocks_step);
    CHECK_FALSE(probe_cell_triggers(world, 0x85u, 6u, ctx));
}

} // namespace
