#include <bof3/story/prologue/mine_triggers.hpp>
#include <bof3/systems/core/trigger_axis.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/story/childhood/woods_triggers.hpp>
#include <bof3/assets/schema/field_story.hpp>

#include <array>
#include <doctest/doctest.h>
#include <limits>

namespace {

using namespace bof3;

TEST_CASE("FieldStory evaluates every chapter, flag, variable, room, leader and scene selector") {
    FieldStory story;
    story.chapter = 3;
    story.scene = 7;
    story.leader = 5;

    CHECK(story.Test(0x0003, 0, 0));
    CHECK_FALSE(story.Test(0x0004, 0, 0));
    story.chapter.reset();
    CHECK(story.Test(0x0002, 2, 0));
    CHECK_FALSE(story.Test(0x0002, 3, 0));

    story = {};
    story.chapter = 3;
    story.conditions = {FieldStory::LocalFlag(3, 5), FieldStory::LocalFlag(4, 1)};
    CHECK(story.Test(0x0205, 0, 0));
    CHECK_FALSE(story.Test(0x0206, 0, 0));
    CHECK(story.Test(FieldStory::LocalFlag(3, 5), 0, 0));
    CHECK(story.Test(FieldStory::LocalFlag(4, 1), 0, 0));
    CHECK_FALSE(story.Test(FieldStory::LocalFlag(4, 2), 0, 0));

    story = {};
    story.script_vars = {5, -2, 256, 0};
    CHECK(story.Test(0x0305, 0, 0));
    CHECK_FALSE(story.Test(0x0304, 0, 0));
    CHECK_FALSE(story.Test(0x0300, 0, 0));
    CHECK_FALSE(story.Test(0x0500, 0, 0));
    CHECK(story.Test(0x0600, 0, 0));
    story.script_vars[1] = 211;
    CHECK(story.Test(0x04d3, 0, 0));
    CHECK_FALSE(story.Test(0x0400, 0, 0));

    story.conditions = {0x0305};
    story.script_vars[0] = 0;
    CHECK(story.Test(0x0305, 0, 0));
    CHECK_FALSE(story.Test(0x0300, 0, 0));

    story = {};
    story.scene = 7;
    CHECK(story.Test(0x0707, 0, 0));
    CHECK_FALSE(story.Test(0x0708, 0, 0));
    CHECK(story.Test(0x0802, 0, 2));
    CHECK_FALSE(story.Test(0x0802, 0, 3));

    story.conditions = {0x0901};
    CHECK(story.Test(0x0901, 0, 0));
    CHECK_FALSE(story.Test(0x0900, 0, 0));
    CHECK_FALSE(story.Test(0x0902, 0, 0));
    story.conditions.clear();
    CHECK_FALSE(story.Test(0x0901, 0, 0));
    CHECK(story.Test(0x0900, 0, 0));
    CHECK(story.Test(0x0902, 0, 0));

    story.leader = 5;
    CHECK(story.Test(0x0b05, 0, 0));
    CHECK_FALSE(story.Test(0x0b06, 0, 0));
    story.leader.reset();
    story.conditions = {0x0b05};
    CHECK(story.Test(0x0b05, 0, 0));
    CHECK_FALSE(story.Test(0x0b06, 0, 0));

    story.chapter = 3;
    CHECK(story.Test(0x0e03, 0, 0));
    CHECK_FALSE(story.Test(0x0e02, 0, 0));
    CHECK(story.Test(0x0e04, 0, 0));
    story.chapter.reset();
    CHECK(story.Test(0x0e02, 2, 0));
    CHECK_FALSE(story.Test(0x0e02, 3, 0));

    story.conditions = {0x0c07};
    CHECK(story.Test(0x0c07, 0, 0));
    CHECK_FALSE(story.Test(0x0c06, 0, 0));
}

TEST_CASE("FieldStory script variable updates saturate and progress tracks visible state") {
    FieldStory first;
    first.chapter = 2;
    first.scene = 4;
    first.step = 6;
    first.scenario = 1;
    first.conditions = {FieldStory::LocalFlag(1, 2)};
    first.SetScriptVar(2, 4);
    FieldStory second = first;
    CHECK(first.SameProgress(second));

    second.room = 7;
    second.leader = 9;
    CHECK(first.SameProgress(second));
    CHECK_FALSE(first == second);
    second.conditions = {FieldStory::LocalFlag(1, 2), 0x0203};
    CHECK_FALSE(first.SameProgress(second));
    second.conditions = first.conditions;
    second.script_vars[2] = 5;
    CHECK_FALSE(first.SameProgress(second));

    first.SetScriptVar(4, 99);
    first.IncScriptVar(4, 5);
    CHECK(first.script_vars[3] == 0);
    first.SetScriptVar(3, std::numeric_limits<i32>::max());
    first.IncScriptVar(3);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::max());
    first.IncScriptVar(3, 50);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::max());
    first.SetScriptVar(3, std::numeric_limits<i32>::min());
    first.IncScriptVar(3, -1);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::min());
    first.SetScriptVar(1, 8);
    first.IncScriptVar(1, -3);
    CHECK(first.script_vars[1] == 5);
}

TEST_CASE("FieldGuard requires every enclosing clause and negates alternatives") {
    FieldStory story;
    story.chapter = 2;
    story.conditions = {FieldStory::LocalFlag(2, 4)};
    FieldGuard guard;
    guard.clauses.push_back({{0x0002, 0x0003}});
    CHECK(guard.Matches(story, 0, 0));
    guard.clauses.push_back({{FieldStory::LocalFlag(2, 4)}, true});
    CHECK_FALSE(guard.Matches(story, 0, 0));
    story.conditions.clear();
    CHECK(guard.Matches(story, 0, 0));
    guard.clauses.back().negate = false;
    CHECK_FALSE(guard.Matches(story, 0, 0));
}

TEST_CASE("MineTriggers and WoodsTriggers evaluate pure step and cell rules") {
    const MineTriggers mine{};
    std::array<u8, 4> flags{};
    flags[0] = u8{1u << 6u};
    const auto mine_hit = mine.Test(2u, 0u, 43, flags);
    CHECK(mine_hit.scene == 7u);
    CHECK_FALSE(mine_hit.blocks_step);

    const auto door = WoodsTriggers::Test(WoodsTriggers::kDefaults,
                                          {.area = 8u, .x = 50.0, .y = 22.0, .facing = 7, .flags = u64{1u} << 3u});
    CHECK(door.scene == 5u);
    CHECK(door.blocks_step);
    CHECK(door.script_active);
}

} // namespace
