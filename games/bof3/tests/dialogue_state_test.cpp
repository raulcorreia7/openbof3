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

DialogueStory orchard_story() {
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

DialogueStory overflow_story() {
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

DialogueChoiceState choice_state(const DialogueFrame& frame, std::string_view id) {
    for (const DialogueChoiceView& choice : frame.choices) {
        if (choice.id == id) return choice.state;
    }
    return DialogueChoiceState::Invalid;
}

void check_named_flags(const DialogueState& state, bool dismissed, bool kept, bool blessed, bool shared) {
    const auto entries = state.named_flags();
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
    world.state.register_story(orchard_story());

    i64 value = 0;
    REQUIRE(world.state.read_variable("4", value));
    CHECK_EQ(value, 55);
    CHECK_FALSE(world.state.read_variable("5", value));
    CHECK_FALSE(world.state.read_variable("256", value));

    world.flags.set(600u);
    bool flag = false;
    REQUIRE(world.state.read_flag("600", flag));
    CHECK(flag);
    CHECK_FALSE(world.state.read_flag("700", flag));
    CHECK_FALSE(world.state.read_flag("", flag));
    CHECK_FALSE(world.state.read_flag("01", flag));

    CHECK_FALSE(world.state.register_flag("42"));
    CHECK_FALSE(world.state.register_variable("0"));
    CHECK_FALSE(world.state.register_flag(""));
    check_named_flags(world.state, false, false, false, false);
    const auto variables = world.state.named_variables();
    REQUIRE_EQ(variables.size(), 1u);
    CHECK_EQ(variables[0].key, "trust");
    CHECK_EQ(variables[0].value, 0);

    const DialogueWrite stock_writes[] = {
        {.key = "600", .kind = DialogueValueKind::Flag, .flag = false},
        {.value = -42, .key = "3", .kind = DialogueValueKind::Variable},
        {.value = 7, .key = {}, .kind = DialogueValueKind::Chapter},
    };
    REQUIRE(world.state.commit(stock_writes));
    CHECK_FALSE(world.flags.test(600u));
    CHECK_EQ(world.scene.variables[3], -42);
    CHECK_EQ(world.scene.scenario_id, 7);
    CHECK_EQ(world.scene.variables.size(), 5u);

    const DialogueWrite out_of_range_stock[] = {
        {.key = "700", .kind = DialogueValueKind::Flag, .flag = true},
    };
    CHECK_FALSE(world.state.commit(out_of_range_stock));
    CHECK_FALSE(world.flags.test(700u));
    const DialogueWrite out_of_range_variable[] = {
        {.value = 1, .key = "5", .kind = DialogueValueKind::Variable},
    };
    CHECK_FALSE(world.state.commit(out_of_range_variable));
    CHECK_EQ(world.scene.variables.size(), 5u);
}

TEST_CASE("Dialogue runner commits the orchard fixture across named and stock state") {
    World shared(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    const DialogueStory story = orchard_story();
    shared.state.register_story(story);
    DialogueRunner runner(story, shared.state.context("en"));
    REQUIRE(runner.start());
    REQUIRE(runner.advance());
    REQUIRE_EQ(runner.frame().node_id, "ask");
    CHECK(choice_state(runner.frame(), "share") == DialogueChoiceState::Available);
    CHECK(choice_state(runner.frame(), "keep") == DialogueChoiceState::Available);
    CHECK(choice_state(runner.frame(), "leave") == DialogueChoiceState::Available);
    REQUIRE(runner.choose("share"));
    CHECK(runner.status() == DialogueStatus::Active);
    CHECK_EQ(runner.frame().node_id, "trusted");
    check_named_flags(shared.state, false, false, true, true);
    const auto shared_vars = shared.state.named_variables();
    REQUIRE_EQ(shared_vars.size(), 1u);
    CHECK_EQ(shared_vars[0].key, "trust");
    CHECK_EQ(shared_vars[0].value, 1);
    CHECK_EQ(shared.scene.scenario_id, 2);
    CHECK_EQ(shared.scene.variables, (std::vector<i32>{1, 2, 3, 4}));
    CHECK(shared.flags.words.empty());
    REQUIRE(runner.advance());
    CHECK(runner.status() == DialogueStatus::Ended);
    CHECK_EQ(runner.frame().node_id, "done");

    World kept(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    kept.state.register_story(story);
    DialogueRunner keep_runner(story, kept.state.context("en"));
    REQUIRE(keep_runner.start());
    REQUIRE(keep_runner.advance());
    REQUIRE(keep_runner.choose("keep"));
    CHECK_EQ(keep_runner.frame().node_id, "farewell");
    check_named_flags(kept.state, false, true, false, false);
    CHECK_EQ(kept.state.named_variables()[0].value, -1);
    CHECK_EQ(kept.scene.scenario_id, 1);
    CHECK_EQ(kept.scene.variables, (std::vector<i32>{1, 2, 3, 4}));

    World left(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    left.state.register_story(story);
    DialogueRunner leave_runner(story, left.state.context("en"));
    REQUIRE(leave_runner.start());
    REQUIRE(leave_runner.advance());
    REQUIRE(leave_runner.choose("leave"));
    CHECK_EQ(leave_runner.frame().node_id, "farewell");
    check_named_flags(left.state, false, false, false, false);
    CHECK_EQ(left.state.named_variables()[0].value, 0);
    CHECK_EQ(left.scene.scenario_id, 1);
    CHECK(left.flags.words.empty());
}

TEST_CASE("Dialogue context reads live borrowed world state") {
    World world(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    const DialogueStory story = orchard_story();
    world.state.register_story(story);
    DialogueRunner runner(story, world.state.context("en"));
    REQUIRE(runner.start());
    REQUIRE(runner.advance());
    CHECK(choice_state(runner.frame(), "leave") == DialogueChoiceState::Available);

    const DialogueWrite dismiss[] = {
        {.key = "dismissed", .kind = DialogueValueKind::Flag, .flag = true},
    };
    REQUIRE(world.state.commit(dismiss));
    REQUIRE(runner.refresh());
    CHECK(choice_state(runner.frame(), "leave") == DialogueChoiceState::Unavailable);

    const DialogueWrite allow[] = {
        {.key = "dismissed", .kind = DialogueValueKind::Flag, .flag = false},
    };
    REQUIRE(world.state.commit(allow));
    REQUIRE(runner.refresh());
    CHECK(choice_state(runner.frame(), "leave") == DialogueChoiceState::Available);
}

TEST_CASE("Dialogue batch commits all domains or leaves every store untouched") {
    World world(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    const DialogueStory story = overflow_story();
    world.state.register_story(story);
    DialogueRunner runner(story, world.state.context("en"));
    REQUIRE(runner.start());
    CHECK_FALSE(runner.choose("go"));
    CHECK(runner.status() == DialogueStatus::Blocked);
    CHECK(runner.blocked() == DialogueBlock::CommitFailed);
    CHECK_EQ(world.scene.scenario_id, 1);
    CHECK_EQ(world.scene.variables, (std::vector<i32>{1, 2, 3, 4}));
    CHECK(world.flags.words.empty());
    CHECK_EQ(world.state.named_flags()[0].value, false);
    CHECK_EQ(world.state.named_variables()[0].value, 0);

    const i64 large = static_cast<i64>((u64{1} << 60u) + 12345u);
    const DialogueWrite all_domains[] = {
        {.key = "12", .kind = DialogueValueKind::Flag, .flag = true},
        {.key = "atomic_flag", .kind = DialogueValueKind::Flag, .flag = true},
        {.value = -7, .key = "1", .kind = DialogueValueKind::Variable},
        {.value = large, .key = "atomic_var", .kind = DialogueValueKind::Variable},
        {.value = 3, .key = {}, .kind = DialogueValueKind::Chapter},
    };
    REQUIRE(world.state.commit(all_domains));
    CHECK(world.flags.test(12u));
    CHECK_EQ(world.scene.variables[1], -7);
    CHECK_EQ(world.scene.scenario_id, 3);
    CHECK_EQ(world.state.named_flags()[0].value, true);
    CHECK_EQ(world.state.named_variables()[0].value, large);

    const DialogueWrite rejected[] = {
        {.key = "12", .kind = DialogueValueKind::Flag, .flag = false},
        {.key = "atomic_flag", .kind = DialogueValueKind::Flag, .flag = false},
        {.value = 5, .key = "atomic_var", .kind = DialogueValueKind::Variable},
        {.value = 9, .key = "4", .kind = DialogueValueKind::Variable},
        {.value = 8, .key = {}, .kind = DialogueValueKind::Chapter},
    };
    CHECK_FALSE(world.state.commit(rejected));
    CHECK(world.flags.test(12u));
    CHECK_EQ(world.scene.variables[1], -7);
    CHECK_EQ(world.scene.scenario_id, 3);
    CHECK_EQ(world.state.named_flags()[0].value, true);
    CHECK_EQ(world.state.named_variables()[0].value, large);

    const DialogueWrite resize_and_fail[] = {
        {.key = "250", .kind = DialogueValueKind::Flag, .flag = true},
        {.value = 1, .key = "4", .kind = DialogueValueKind::Variable},
    };
    CHECK_FALSE(world.state.commit(resize_and_fail));
    CHECK_EQ(world.flags.words.size(), 1u);
    CHECK_FALSE(world.flags.test(250u));

    const DialogueWrite unregistered[] = {
        {.key = "missing_flag", .kind = DialogueValueKind::Flag, .flag = true},
    };
    CHECK_FALSE(world.state.commit(unregistered));
    bool missing = true;
    CHECK_FALSE(world.state.read_flag("missing_flag", missing));
    i64 value = 0;
    CHECK_FALSE(world.state.read_variable("missing_var", value));
    CHECK(world.state.commit({}));
    CHECK_EQ(world.scene.scenario_id, 3);
    CHECK_EQ(world.scene.variables, (std::vector<i32>{1, -7, 3, 4}));
}

TEST_CASE("Dialogue named state is world-local, sorted and durable across runners") {
    const DialogueStory story = orchard_story();
    World first(ScenarioState{.scenario_id = 1, .variables = {1, 2, 3, 4}});
    World second(ScenarioState{.scenario_id = 1, .variables = {5, 6, 7, 8}});
    first.state.register_story(story);
    second.state.register_story(story);

    DialogueRunner share_runner(story, first.state.context());
    REQUIRE(share_runner.start());
    REQUIRE(share_runner.advance());
    REQUIRE(share_runner.choose("share"));
    DialogueRunner keep_runner(story, second.state.context());
    REQUIRE(keep_runner.start());
    REQUIRE(keep_runner.advance());
    REQUIRE(keep_runner.choose("keep"));

    CHECK_EQ(first.state.named_variables()[0].value, 1);
    CHECK_EQ(second.state.named_variables()[0].value, -1);
    CHECK_EQ(first.scene.scenario_id, 2);
    CHECK_EQ(second.scene.scenario_id, 1);
    check_named_flags(first.state, false, false, true, true);
    check_named_flags(second.state, false, true, false, false);

    REQUIRE(second.state.register_variable("aaa"));
    second.state.register_story(story);
    const auto entries = second.state.named_variables();
    REQUIRE_EQ(entries.size(), 2u);
    CHECK_EQ(entries[0].key, "aaa");
    CHECK_EQ(entries[0].value, 0);
    CHECK_EQ(entries[1].key, "trust");
    CHECK_EQ(entries[1].value, -1);

    DialogueRunner recreated(story, first.state.context());
    REQUIRE(recreated.start());
    CHECK_EQ(recreated.frame().node_id, "arrival");
    CHECK_EQ(first.state.named_variables()[0].value, 1);
    check_named_flags(first.state, false, false, true, true);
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
    REQUIRE(world.state.commit(clear_high));
    CHECK(world.flags.words.empty());

    const DialogueWrite set_and_clear[] = {
        {.key = "600", .kind = DialogueValueKind::Flag, .flag = true},
        {.key = "650", .kind = DialogueValueKind::Flag, .flag = false},
    };
    REQUIRE(world.state.commit(set_and_clear));
    CHECK_EQ(world.flags.words.size(), 10u);
    CHECK(world.flags.test(600u));
    CHECK_FALSE(world.flags.test(650u));

    const DialogueWrite clear_existing[] = {
        {.key = "600", .kind = DialogueValueKind::Flag, .flag = false},
        {.key = "699", .kind = DialogueValueKind::Flag, .flag = false},
    };
    REQUIRE(world.state.commit(clear_existing));
    CHECK_EQ(world.flags.words.size(), 10u);
    CHECK_FALSE(world.flags.test(600u));
}

} // namespace
