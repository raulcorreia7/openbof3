#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>

#include "sys/dialogue/dialogue_state.hpp"

#include <doctest/doctest.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;

DialogueStory OrchardStory() {
    DialogueStory story;
    story.id = "orchard_gate";
    story.initial = "arrival";
    story.nodes = {
        DialogueNode{"arrival", DialogueLine{"mira", "orchard.arrival", "ask"}},
        DialogueNode{
            "ask",
            DialogueChoiceNode{
                "orchard.ask",
                {
                    DialogueChoice{
                        "share",
                        "orchard.choice.share",
                        {},
                        {
                            DialogueFlagEffect{"shared_apple", DialogueFlagOp::Set},
                            DialogueVariableEffect{"trust", DialogueVariableOp::Add, 1},
                        },
                        "ledger",
                    },
                    DialogueChoice{
                        "keep",
                        "orchard.choice.keep",
                        {},
                        {
                            DialogueFlagEffect{"kept_apple", DialogueFlagOp::Set},
                            DialogueVariableEffect{"trust", DialogueVariableOp::Subtract, 1},
                        },
                        "ledger",
                    },
                    DialogueChoice{
                        "leave",
                        "orchard.choice.leave",
                        {DialogueFlagCondition{"dismissed", false}},
                        {},
                        "farewell",
                    },
                },
            },
        },
        DialogueNode{
            "ledger",
            DialogueBranch{
                {
                    DialogueBranchEdge{
                        {
                            DialogueVariableCondition{"trust", DialogueCompare::GreaterEqual, 1},
                            DialogueChapterCondition{DialogueCompare::GreaterEqual, 1},
                        },
                        {DialogueFlagEffect{"orchard_blessed", DialogueFlagOp::Set}, DialogueChapterEffect{2}},
                        "trusted",
                    },
                    DialogueBranchEdge{{}, {}, "farewell"},
                },
            },
        },
        DialogueNode{"trusted", DialogueLine{"mira", "orchard.trusted", "done"}},
        DialogueNode{"farewell", DialogueLine{"", "orchard.farewell", "done"}},
        DialogueNode{"done", DialogueEnd{"orchard.ending"}},
    };
    return story;
}

DialogueStory OverflowStory() {
    DialogueStory story;
    story.id = "atomic";
    story.initial = "ask";
    story.nodes = {
        DialogueNode{
            "ask",
            DialogueChoiceNode{
                "atomic.ask",
                {
                    DialogueChoice{
                        "go",
                        "atomic.go",
                        {},
                        {
                            DialogueFlagEffect{"atomic_flag", DialogueFlagOp::Set},
                            DialogueVariableEffect{"atomic_var", DialogueVariableOp::Set, 9},
                            DialogueChapterEffect{static_cast<i64>(u64{1} << 40u)},
                        },
                        "done",
                    },
                },
            },
        },
        DialogueNode{"done", DialogueEnd{"atomic.done"}},
    };
    return story;
}

DialogueChoiceState ChoiceState(const DialogueFrame& frame, std::string_view id) {
    for (const DialogueChoiceView& choice : frame.choices) {
        if (choice.id == id) return choice.state;
    }
    return DialogueChoiceState::Invalid;
}

void CheckNamedFlags(const DialogueState& state, bool dismissed, bool kept, bool blessed, bool shared) {
    const auto entries = state.NamedFlags();
    REQUIRE_EQ(entries.size(), 4u);
    CHECK_EQ(entries[0].key, "dismissed");
    CHECK_EQ(entries[0].value, dismissed);
    CHECK_EQ(entries[1].key, "kept_apple");
    CHECK_EQ(entries[1].value, kept);
    CHECK_EQ(entries[2].key, "orchard_blessed");
    CHECK_EQ(entries[2].value, blessed);
    CHECK_EQ(entries[3].key, "shared_apple");
    CHECK_EQ(entries[3].value, shared);
}

struct World {
    ScenarioState scene;
    FlagStore flags;
    DialogueState state;

    explicit World(ScenarioState initial, u32 stock_flags = 700u)
        : scene(std::move(initial)), flags(), state(scene, flags, stock_flags) {
        if (scene.variables.empty()) scene.variables.resize(4);
    }
};

TEST_CASE("Dialogue state maps stock IDs directly and keeps named values distinct") {
    ScenarioState scene;
    scene.scenario_id = 1;
    scene.variables = {11, 22, 33, 44, 55};
    World world(std::move(scene));
    world.state.RegisterStory(OrchardStory());

    i64 value = 0;
    REQUIRE(world.state.ReadVariable("4", value));
    CHECK_EQ(value, 55);
    CHECK_FALSE(world.state.ReadVariable("5", value));
    CHECK_FALSE(world.state.ReadVariable("256", value));

    world.flags.Set(600u);
    bool flag = false;
    REQUIRE(world.state.ReadFlag("600", flag));
    CHECK(flag);
    CHECK_FALSE(world.state.ReadFlag("700", flag));
    CHECK_FALSE(world.state.ReadFlag("", flag));
    CHECK_FALSE(world.state.ReadFlag("01", flag));

    CHECK_FALSE(world.state.RegisterFlag("42"));
    CHECK_FALSE(world.state.RegisterVariable("0"));
    CHECK_FALSE(world.state.RegisterFlag(""));
    CheckNamedFlags(world.state, false, false, false, false);
    const auto variables = world.state.NamedVariables();
    REQUIRE_EQ(variables.size(), 1u);
    CHECK_EQ(variables[0].key, "trust");
    CHECK_EQ(variables[0].value, 0);

    const DialogueWrite stock_writes[] = {
        {.key = "600", .kind = DialogueValueKind::Flag, .flag = false},
        {.value = -42, .key = "3", .kind = DialogueValueKind::Variable},
        {.value = 7, .key = {}, .kind = DialogueValueKind::Chapter},
    };
    REQUIRE(world.state.Commit(stock_writes));
    CHECK_FALSE(world.flags.Test(600u));
    CHECK_EQ(world.scene.variables[3], -42);
    CHECK_EQ(world.scene.scenario_id, 7);
    CHECK_EQ(world.scene.variables.size(), 5u);

    const DialogueWrite out_of_range_stock[] = {
        {.key = "700", .kind = DialogueValueKind::Flag, .flag = true},
    };
    CHECK_FALSE(world.state.Commit(out_of_range_stock));
    CHECK_FALSE(world.flags.Test(700u));
    const DialogueWrite out_of_range_variable[] = {
        {.value = 1, .key = "5", .kind = DialogueValueKind::Variable},
    };
    CHECK_FALSE(world.state.Commit(out_of_range_variable));
    CHECK_EQ(world.scene.variables.size(), 5u);
}

TEST_CASE("Dialogue runner commits the orchard fixture across named and stock state") {
    World shared(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    const DialogueStory story = OrchardStory();
    shared.state.RegisterStory(story);
    DialogueRunner runner(story, shared.state.Context("en"));
    REQUIRE(runner.Start());
    REQUIRE(runner.Advance());
    REQUIRE_EQ(runner.Frame().node_id, "ask");
    CHECK(ChoiceState(runner.Frame(), "share") == DialogueChoiceState::Available);
    CHECK(ChoiceState(runner.Frame(), "keep") == DialogueChoiceState::Available);
    CHECK(ChoiceState(runner.Frame(), "leave") == DialogueChoiceState::Available);
    REQUIRE(runner.Choose("share"));
    CHECK(runner.Status() == DialogueStatus::Active);
    CHECK_EQ(runner.Frame().node_id, "trusted");
    CheckNamedFlags(shared.state, false, false, true, true);
    const auto shared_vars = shared.state.NamedVariables();
    REQUIRE_EQ(shared_vars.size(), 1u);
    CHECK_EQ(shared_vars[0].key, "trust");
    CHECK_EQ(shared_vars[0].value, 1);
    CHECK_EQ(shared.scene.scenario_id, 2);
    CHECK_EQ(shared.scene.variables, (std::vector<i32>{1, 2, 3, 4}));
    CHECK(shared.flags.words.empty());
    REQUIRE(runner.Advance());
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK_EQ(runner.Frame().node_id, "done");

    World kept(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    kept.state.RegisterStory(story);
    DialogueRunner keep_runner(story, kept.state.Context("en"));
    REQUIRE(keep_runner.Start());
    REQUIRE(keep_runner.Advance());
    REQUIRE(keep_runner.Choose("keep"));
    CHECK_EQ(keep_runner.Frame().node_id, "farewell");
    CheckNamedFlags(kept.state, false, true, false, false);
    CHECK_EQ(kept.state.NamedVariables()[0].value, -1);
    CHECK_EQ(kept.scene.scenario_id, 1);
    CHECK_EQ(kept.scene.variables, (std::vector<i32>{1, 2, 3, 4}));

    World left(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    left.state.RegisterStory(story);
    DialogueRunner leave_runner(story, left.state.Context("en"));
    REQUIRE(leave_runner.Start());
    REQUIRE(leave_runner.Advance());
    REQUIRE(leave_runner.Choose("leave"));
    CHECK_EQ(leave_runner.Frame().node_id, "farewell");
    CheckNamedFlags(left.state, false, false, false, false);
    CHECK_EQ(left.state.NamedVariables()[0].value, 0);
    CHECK_EQ(left.scene.scenario_id, 1);
    CHECK(left.flags.words.empty());
}

TEST_CASE("Dialogue context reads live borrowed world state") {
    World world(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    const DialogueStory story = OrchardStory();
    world.state.RegisterStory(story);
    DialogueRunner runner(story, world.state.Context("en"));
    REQUIRE(runner.Start());
    REQUIRE(runner.Advance());
    CHECK(ChoiceState(runner.Frame(), "leave") == DialogueChoiceState::Available);

    const DialogueWrite dismiss[] = {
        {.key = "dismissed", .kind = DialogueValueKind::Flag, .flag = true},
    };
    REQUIRE(world.state.Commit(dismiss));
    REQUIRE(runner.Refresh());
    CHECK(ChoiceState(runner.Frame(), "leave") == DialogueChoiceState::Unavailable);

    const DialogueWrite allow[] = {
        {.key = "dismissed", .kind = DialogueValueKind::Flag, .flag = false},
    };
    REQUIRE(world.state.Commit(allow));
    REQUIRE(runner.Refresh());
    CHECK(ChoiceState(runner.Frame(), "leave") == DialogueChoiceState::Available);
}

TEST_CASE("Dialogue batch commits all domains or leaves every store untouched") {
    World world(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    const DialogueStory story = OverflowStory();
    world.state.RegisterStory(story);
    DialogueRunner runner(story, world.state.Context("en"));
    REQUIRE(runner.Start());
    CHECK_FALSE(runner.Choose("go"));
    CHECK(runner.Status() == DialogueStatus::Blocked);
    CHECK(runner.Blocked() == DialogueBlock::CommitFailed);
    CHECK_EQ(world.scene.scenario_id, 1);
    CHECK_EQ(world.scene.variables, (std::vector<i32>{1, 2, 3, 4}));
    CHECK(world.flags.words.empty());
    CHECK_EQ(world.state.NamedFlags()[0].value, false);
    CHECK_EQ(world.state.NamedVariables()[0].value, 0);

    const i64 large = static_cast<i64>((u64{1} << 60u) + 12345u);
    const DialogueWrite all_domains[] = {
        {.key = "12", .kind = DialogueValueKind::Flag, .flag = true},
        {.key = "atomic_flag", .kind = DialogueValueKind::Flag, .flag = true},
        {.value = -7, .key = "1", .kind = DialogueValueKind::Variable},
        {.value = large, .key = "atomic_var", .kind = DialogueValueKind::Variable},
        {.value = 3, .key = {}, .kind = DialogueValueKind::Chapter},
    };
    REQUIRE(world.state.Commit(all_domains));
    CHECK(world.flags.Test(12u));
    CHECK_EQ(world.scene.variables[1], -7);
    CHECK_EQ(world.scene.scenario_id, 3);
    CHECK_EQ(world.state.NamedFlags()[0].value, true);
    CHECK_EQ(world.state.NamedVariables()[0].value, large);

    const DialogueWrite rejected[] = {
        {.key = "12", .kind = DialogueValueKind::Flag, .flag = false},
        {.key = "atomic_flag", .kind = DialogueValueKind::Flag, .flag = false},
        {.value = 5, .key = "atomic_var", .kind = DialogueValueKind::Variable},
        {.value = 9, .key = "4", .kind = DialogueValueKind::Variable},
        {.value = 8, .key = {}, .kind = DialogueValueKind::Chapter},
    };
    CHECK_FALSE(world.state.Commit(rejected));
    CHECK(world.flags.Test(12u));
    CHECK_EQ(world.scene.variables[1], -7);
    CHECK_EQ(world.scene.scenario_id, 3);
    CHECK_EQ(world.state.NamedFlags()[0].value, true);
    CHECK_EQ(world.state.NamedVariables()[0].value, large);

    const DialogueWrite resize_and_fail[] = {
        {.key = "250", .kind = DialogueValueKind::Flag, .flag = true},
        {.value = 1, .key = "4", .kind = DialogueValueKind::Variable},
    };
    CHECK_FALSE(world.state.Commit(resize_and_fail));
    CHECK_EQ(world.flags.words.size(), 1u);
    CHECK_FALSE(world.flags.Test(250u));

    const DialogueWrite unregistered[] = {
        {.key = "missing_flag", .kind = DialogueValueKind::Flag, .flag = true},
    };
    CHECK_FALSE(world.state.Commit(unregistered));
    bool missing = true;
    CHECK_FALSE(world.state.ReadFlag("missing_flag", missing));
    i64 value = 0;
    CHECK_FALSE(world.state.ReadVariable("missing_var", value));
    CHECK(world.state.Commit({}));
    CHECK_EQ(world.scene.scenario_id, 3);
    CHECK_EQ(world.scene.variables, (std::vector<i32>{1, -7, 3, 4}));
}

TEST_CASE("Dialogue named state is world-local, sorted and durable across runners") {
    const DialogueStory story = OrchardStory();
    World first(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    World second(ScenarioState{.scenario_id = 1, .variables = {5, 6, 7, 8}});
    first.state.RegisterStory(story);
    second.state.RegisterStory(story);

    DialogueRunner share_runner(story, first.state.Context());
    REQUIRE(share_runner.Start());
    REQUIRE(share_runner.Advance());
    REQUIRE(share_runner.Choose("share"));
    DialogueRunner keep_runner(story, second.state.Context());
    REQUIRE(keep_runner.Start());
    REQUIRE(keep_runner.Advance());
    REQUIRE(keep_runner.Choose("keep"));

    CHECK_EQ(first.state.NamedVariables()[0].value, 1);
    CHECK_EQ(second.state.NamedVariables()[0].value, -1);
    CHECK_EQ(first.scene.scenario_id, 2);
    CHECK_EQ(second.scene.scenario_id, 1);
    CheckNamedFlags(first.state, false, false, true, true);
    CheckNamedFlags(second.state, false, true, false, false);

    REQUIRE(second.state.RegisterVariable("aaa"));
    second.state.RegisterStory(story);
    const auto entries = second.state.NamedVariables();
    REQUIRE_EQ(entries.size(), 2u);
    CHECK_EQ(entries[0].key, "aaa");
    CHECK_EQ(entries[0].value, 0);
    CHECK_EQ(entries[1].key, "trust");
    CHECK_EQ(entries[1].value, -1);

    DialogueRunner recreated(story, first.state.Context());
    REQUIRE(recreated.Start());
    CHECK_EQ(recreated.Frame().node_id, "arrival");
    CHECK_EQ(first.state.NamedVariables()[0].value, 1);
    CheckNamedFlags(first.state, false, false, true, true);
}

TEST_CASE("Dialogue stock flag clears do not grow flag storage") {
    ScenarioState scene{};
    scene.scenario_id = 1;
    scene.variables = {1, 2, 3, 4};
    World world(std::move(scene), 700u);
    CHECK(world.flags.words.empty());

    const DialogueWrite clear_high[] = {
        {.key = "600", .kind = DialogueValueKind::Flag, .flag = false},
    };
    REQUIRE(world.state.Commit(clear_high));
    CHECK(world.flags.words.empty());

    const DialogueWrite set_and_clear[] = {
        {.key = "600", .kind = DialogueValueKind::Flag, .flag = true},
        {.key = "650", .kind = DialogueValueKind::Flag, .flag = false},
    };
    REQUIRE(world.state.Commit(set_and_clear));
    CHECK_EQ(world.flags.words.size(), 10u);
    CHECK(world.flags.Test(600u));
    CHECK_FALSE(world.flags.Test(650u));

    const DialogueWrite clear_existing[] = {
        {.key = "600", .kind = DialogueValueKind::Flag, .flag = false},
        {.key = "699", .kind = DialogueValueKind::Flag, .flag = false},
    };
    REQUIRE(world.state.Commit(clear_existing));
    CHECK_EQ(world.flags.words.size(), 10u);
    CHECK_FALSE(world.flags.Test(600u));
}

} // namespace
