#include "sys/dialogue/dialogue_data.hpp"

#include <cstddef>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace bof3;

std::string read_fixture() {
    const auto path = std::filesystem::path{__FILE__}.parent_path() / "fixtures" / "dialogue.toml";
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.good());
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

void expect_error(std::string_view source, std::string_view fragment) {
    INFO(source);
    const auto parsed = parse_dialogue(source);
    REQUIRE_MESSAGE(!parsed.has_value(), "expected parse failure");
    INFO(parsed.error());
    CHECK(parsed.error().find(fragment) != std::string::npos);
}

TEST_CASE("dialogue fixture parses into the typed story model") {
    const auto story = parse_dialogue(read_fixture());
    REQUIRE(story.has_value());
    CHECK(validate(*story).empty());
    CHECK_EQ(story->id, "orchard_gate");
    CHECK_EQ(story->initial, "arrival");
    REQUIRE_EQ(story->nodes.size(), 6u);

    const auto* arrival = std::get_if<DialogueLine>(&story->nodes[0].body);
    REQUIRE(arrival != nullptr);
    CHECK_EQ(story->nodes[0].id, "arrival");
    CHECK_EQ(arrival->speaker_key, "mira");
    CHECK_EQ(arrival->text_key, "orchard.arrival");
    CHECK_EQ(arrival->target, "ask");

    const auto* ask = std::get_if<DialogueChoiceNode>(&story->nodes[1].body);
    REQUIRE(ask != nullptr);
    CHECK_EQ(ask->prompt_key, "orchard.ask");
    REQUIRE_EQ(ask->choices.size(), 3u);

    const auto& share = ask->choices[0];
    CHECK_EQ(share.id, "share");
    CHECK_EQ(share.text_key, "orchard.choice.share");
    CHECK_EQ(share.target, "ledger");
    CHECK(share.conditions.empty());
    REQUIRE_EQ(share.effects.size(), 2u);
    const auto* shared = std::get_if<DialogueFlagEffect>(share.effects.data());
    REQUIRE(shared != nullptr);
    CHECK_EQ(shared->key, "shared_apple");
    CHECK(shared->op == DialogueFlagOp::Set);
    const auto* trust_add = std::get_if<DialogueVariableEffect>(&share.effects[1]);
    REQUIRE(trust_add != nullptr);
    CHECK_EQ(trust_add->key, "trust");
    CHECK(trust_add->op == DialogueVariableOp::Add);
    CHECK_EQ(trust_add->value, 1);

    const auto& keep = ask->choices[1];
    CHECK_EQ(keep.id, "keep");
    REQUIRE_EQ(keep.effects.size(), 2u);
    const auto* kept = std::get_if<DialogueFlagEffect>(keep.effects.data());
    REQUIRE(kept != nullptr);
    CHECK_EQ(kept->key, "kept_apple");
    const auto* trust_sub = std::get_if<DialogueVariableEffect>(&keep.effects[1]);
    REQUIRE(trust_sub != nullptr);
    CHECK(trust_sub->op == DialogueVariableOp::Subtract);
    CHECK_EQ(trust_sub->value, 1);

    const auto& leave = ask->choices[2];
    CHECK_EQ(leave.id, "leave");
    CHECK_EQ(leave.target, "farewell");
    REQUIRE_EQ(leave.conditions.size(), 1u);
    const auto* dismissed = std::get_if<DialogueFlagCondition>(leave.conditions.data());
    REQUIRE(dismissed != nullptr);
    CHECK_EQ(dismissed->key, "dismissed");
    CHECK_FALSE(dismissed->value);
    CHECK(leave.effects.empty());

    const auto* ledger = std::get_if<DialogueBranch>(&story->nodes[2].body);
    REQUIRE(ledger != nullptr);
    CHECK_EQ(story->nodes[2].id, "ledger");
    REQUIRE_EQ(ledger->edges.size(), 2u);

    const auto& guarded = ledger->edges[0];
    CHECK_EQ(guarded.target, "trusted");
    REQUIRE_EQ(guarded.conditions.size(), 2u);
    const auto* trust_guard = std::get_if<DialogueVariableCondition>(guarded.conditions.data());
    REQUIRE(trust_guard != nullptr);
    CHECK_EQ(trust_guard->key, "trust");
    CHECK(trust_guard->compare == DialogueCompare::GreaterEqual);
    CHECK_EQ(trust_guard->value, 1);
    const auto* chapter_guard = std::get_if<DialogueChapterCondition>(&guarded.conditions[1]);
    REQUIRE(chapter_guard != nullptr);
    CHECK(chapter_guard->compare == DialogueCompare::GreaterEqual);
    CHECK_EQ(chapter_guard->value, 1);
    REQUIRE_EQ(guarded.effects.size(), 2u);
    const auto* blessed = std::get_if<DialogueFlagEffect>(guarded.effects.data());
    REQUIRE(blessed != nullptr);
    CHECK_EQ(blessed->key, "orchard_blessed");
    const auto* chapter_set = std::get_if<DialogueChapterEffect>(&guarded.effects[1]);
    REQUIRE(chapter_set != nullptr);
    CHECK_EQ(chapter_set->value, 2);

    const auto& fallback = ledger->edges[1];
    CHECK_EQ(fallback.target, "farewell");
    CHECK(fallback.conditions.empty());
    CHECK(fallback.effects.empty());

    const auto* trusted = std::get_if<DialogueLine>(&story->nodes[3].body);
    REQUIRE(trusted != nullptr);
    CHECK_EQ(story->nodes[3].id, "trusted");
    CHECK_EQ(trusted->speaker_key, "mira");
    CHECK_EQ(trusted->text_key, "orchard.trusted");
    CHECK_EQ(trusted->target, "done");

    const auto* farewell = std::get_if<DialogueLine>(&story->nodes[4].body);
    REQUIRE(farewell != nullptr);
    CHECK_EQ(story->nodes[4].id, "farewell");
    CHECK(farewell->speaker_key.empty());
    CHECK_EQ(farewell->text_key, "orchard.farewell");
    CHECK_EQ(farewell->target, "done");

    const auto* done = std::get_if<DialogueEnd>(&story->nodes[5].body);
    REQUIRE(done != nullptr);
    CHECK_EQ(story->nodes[5].id, "done");
    CHECK_EQ(done->ending_key, "orchard.ending");
}

TEST_CASE("dialogue parser supports every guarded condition and effect variant") {
    constexpr std::string_view source = R"toml(
version = 1
id = "ops"
initial = "start"

[[nodes]]
id = "start"
kind = "branch"

[[nodes.edges]]
target = "finish"
conditions = [
    { flag = "default_true" },
    { flag = "explicit_false", value = false },
    { variable = "eq", compare = "equal", value = 1 },
    { variable = "ne", compare = "not_equal", value = 1 },
    { variable = "lt", compare = "less", value = 1 },
    { variable = "le", compare = "less_equal", value = 1 },
    { variable = "gt", compare = "greater", value = 1 },
    { variable = "ge", compare = "greater_equal", value = 1 },
    { variable = "default_eq", value = 1 },
    { chapter = 1 },
    { chapter = 2, compare = "less" },
]
effects = [
    { flag = "flag_set" },
    { flag = "flag_clear", op = "clear" },
    { flag = "flag_toggle", op = "toggle" },
    { variable = "var_set", value = 10 },
    { variable = "var_add", op = "add", value = 2 },
    { variable = "var_sub", op = "subtract", value = 3 },
    { chapter = 3 },
]

[[nodes]]
id = "finish"
kind = "end"
ending = "ops.ending"
)toml";

    const auto story = parse_dialogue(source);
    REQUIRE(story.has_value());
    const auto* branch = std::get_if<DialogueBranch>(&story->nodes[0].body);
    REQUIRE(branch != nullptr);
    REQUIRE_EQ(branch->edges.size(), 1u);
    const auto& edge = branch->edges.front();
    REQUIRE_EQ(edge.conditions.size(), 11u);

    const auto* flag_true = std::get_if<DialogueFlagCondition>(edge.conditions.data());
    REQUIRE(flag_true != nullptr);
    CHECK_EQ(flag_true->key, "default_true");
    CHECK(flag_true->value);
    const auto* flag_false = std::get_if<DialogueFlagCondition>(&edge.conditions[1]);
    REQUIRE(flag_false != nullptr);
    CHECK_EQ(flag_false->key, "explicit_false");
    CHECK_FALSE(flag_false->value);

    constexpr DialogueCompare compares[] = {
        DialogueCompare::Equal,   DialogueCompare::NotEqual,     DialogueCompare::Less, DialogueCompare::LessEqual,
        DialogueCompare::Greater, DialogueCompare::GreaterEqual, DialogueCompare::Equal};
    for (usize i = 0; i < 7u; ++i) {
        const auto* variable = std::get_if<DialogueVariableCondition>(&edge.conditions[2u + i]);
        REQUIRE(variable != nullptr);
        CHECK(variable->compare == compares[i]);
        CHECK_EQ(variable->value, 1);
    }
    const auto* chapter_equal = std::get_if<DialogueChapterCondition>(&edge.conditions[9]);
    REQUIRE(chapter_equal != nullptr);
    CHECK(chapter_equal->compare == DialogueCompare::Equal);
    CHECK_EQ(chapter_equal->value, 1);
    const auto* chapter_less = std::get_if<DialogueChapterCondition>(&edge.conditions[10]);
    REQUIRE(chapter_less != nullptr);
    CHECK(chapter_less->compare == DialogueCompare::Less);
    CHECK_EQ(chapter_less->value, 2);

    REQUIRE_EQ(edge.effects.size(), 7u);
    const auto* flag_set = std::get_if<DialogueFlagEffect>(edge.effects.data());
    REQUIRE(flag_set != nullptr);
    CHECK(flag_set->op == DialogueFlagOp::Set);
    const auto* flag_clear = std::get_if<DialogueFlagEffect>(&edge.effects[1]);
    REQUIRE(flag_clear != nullptr);
    CHECK(flag_clear->op == DialogueFlagOp::Clear);
    const auto* flag_toggle = std::get_if<DialogueFlagEffect>(&edge.effects[2]);
    REQUIRE(flag_toggle != nullptr);
    CHECK(flag_toggle->op == DialogueFlagOp::Toggle);

    const auto* var_set = std::get_if<DialogueVariableEffect>(&edge.effects[3]);
    REQUIRE(var_set != nullptr);
    CHECK(var_set->op == DialogueVariableOp::Set);
    CHECK_EQ(var_set->value, 10);
    const auto* var_add = std::get_if<DialogueVariableEffect>(&edge.effects[4]);
    REQUIRE(var_add != nullptr);
    CHECK(var_add->op == DialogueVariableOp::Add);
    CHECK_EQ(var_add->value, 2);
    const auto* var_sub = std::get_if<DialogueVariableEffect>(&edge.effects[5]);
    REQUIRE(var_sub != nullptr);
    CHECK(var_sub->op == DialogueVariableOp::Subtract);
    CHECK_EQ(var_sub->value, 3);

    const auto* chapter = std::get_if<DialogueChapterEffect>(&edge.effects[6]);
    REQUIRE(chapter != nullptr);
    CHECK_EQ(chapter->value, 3);
}

TEST_CASE("dialogue parser rejects malformed schema, values and references") {
    const auto root = [](std::string_view fields) {
        return std::string("version = 1\nid = \"story\"\ninitial = \"start\"\n") + std::string(fields);
    };
    const auto one = [&root](std::string_view node) { return root("[[nodes]]\n" + std::string(node)); };

    expect_error("version = ", "malformed TOML");
    expect_error("version = 1\nversion = 1\nid = \"story\"\ninitial = \"start\"\nnodes = []\n", "malformed TOML");
    expect_error("version = 2\nid = \"story\"\ninitial = \"start\"\nnodes = []\n",
                 "unsupported dialogue schema version 2");
    expect_error("id = \"story\"\ninitial = \"start\"\nnodes = []\n", "missing required key 'version'");
    expect_error("version = \"1\"\nid = \"story\"\ninitial = \"start\"\nnodes = []\n", "expected an integer");
    expect_error(root("extra = true\nnodes = []\n"), "unknown key 'extra'");
    expect_error("version = 1\nid = 7\ninitial = \"start\"\nnodes = []\n", "dialogue.id: expected a string");
    expect_error(root("nodes = \"none\"\n"), "dialogue.nodes: expected an array");
    expect_error(root("nodes = [1]\n"), "dialogue.nodes[0]: expected a table");
    expect_error(root("nodes = []\n"), "missing initial node");
    expect_error("version = 1\nid = \"story\"\ninitial = \"\"\nnodes = []\n", "empty initial node");
    expect_error("version = 1\nid = \"\"\ninitial = \"start\"\n[[nodes]]\nid = \"start\"\nkind = \"end\"\nending = "
                 "\"end\"\n",
                 "empty story id");
    expect_error(root("[[nodes]]\nid = \"start\"\nkind = \"end\"\nending = \"end\"\n[[nodes]]\nid = \"start\"\nkind = "
                      "\"end\"\nending = \"end\"\n"),
                 "duplicate node id");

    expect_error(one("id = \"start\"\nkind = \"end\"\nending = \"end\"\nmusic = \"x\"\n"), "unknown key 'music'");
    expect_error(one("id = \"start\"\nkind = 1\n"), "dialogue.nodes[0].kind: expected a string");
    expect_error(one("id = \"start\"\nkind = \"dialogue\"\n"), "unknown node kind 'dialogue'");
    expect_error(one("id = \"start\"\nkind = \"end\"\n"), "missing required key 'ending'");
    expect_error(one("id = \"start\"\nkind = \"end\"\nending = \"\"\n"), "empty ending key");
    expect_error(one("id = \"\"\nkind = \"end\"\nending = \"end\"\n"), "empty node id");
    expect_error(one("id = \"start\"\nkind = \"line\"\ntext = 5\nnext = \"start\"\n"),
                 "dialogue.nodes[0].text: expected a string");
    expect_error(one("id = \"start\"\nkind = \"line\"\ntext = \"t\"\nnext = \"start\"\nspeaker = true\n"),
                 "dialogue.nodes[0].speaker: expected a string");
    expect_error(one("id = \"start\"\nkind = \"line\"\ntext = \"\"\nnext = \"start\"\n"), "empty text key");
    expect_error(one("id = \"start\"\nkind = \"line\"\ntext = \"t\"\nnext = \"missing\"\n"), "missing target node");
    expect_error(one("id = \"start\"\nkind = \"line\"\ntext = \"t\"\n"), "missing required key 'next'");

    expect_error(one("id = \"start\"\nkind = \"choice\"\nprompt = \"p\"\nchoices = \"none\"\n"),
                 "dialogue.nodes[0].choices: expected an array");
    expect_error(one("id = \"start\"\nkind = \"choice\"\nprompt = \"p\"\nchoices = [1]\n"),
                 "dialogue.nodes[0].choices[0]: expected a table");
    expect_error(one("id = \"start\"\nkind = \"choice\"\nprompt = \"p\"\nchoices = []\n"), "empty choice list");
    expect_error(one("id = \"start\"\nkind = \"choice\"\nchoices = []\n"), "missing required key 'prompt'");
    expect_error(one("id = \"start\"\nkind = \"choice\"\nprompt = \"p\"\nchoices = [{ id = \"a\", text = \"t\", next = "
                     "\"start\", icon = \"x\" }]\n"),
                 "unknown key 'icon'");
    expect_error(one("id = \"start\"\nkind = \"choice\"\nprompt = \"p\"\nchoices = [\n"
                     "  { id = \"a\", text = \"t\", next = \"start\" },\n"
                     "  { id = \"a\", text = \"t\", next = \"start\" },\n"
                     "]\n"),
                 "duplicate choice id");
    expect_error(one("id = \"start\"\nkind = \"choice\"\nprompt = \"p\"\nchoices = [{ id = \"\", text = \"t\", next = "
                     "\"start\" }]\n"),
                 "empty choice id");
    expect_error(one("id = \"start\"\nkind = \"choice\"\nprompt = \"p\"\nchoices = [{ id = \"a\", text = \"t\", next = "
                     "\"nowhere\" }]\n"),
                 "missing target node");

    expect_error(one("id = \"start\"\nkind = \"branch\"\n"), "missing required key 'edges'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = \"none\"\n"),
                 "dialogue.nodes[0].edges: expected an array");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [1]\n"),
                 "dialogue.nodes[0].edges[0]: expected a table");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = []\n"), "empty branch");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", weight = 1 }]\n"),
                 "unknown key 'weight'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"nowhere\" }]\n"), "missing target node");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ conditions = [] }]\n"),
                 "missing required key 'target'");

    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = \"none\" }]\n"),
                 "dialogue.nodes[0].edges[0].conditions: expected an array");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [1] }]\n"),
                 "dialogue.nodes[0].edges[0].conditions[0]: expected a table");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [1] }]\n"),
                 "dialogue.nodes[0].edges[0].effects[0]: expected a table");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ value = 1 }] "
                     "}]\n"),
                 "condition requires exactly one of 'flag', 'variable' or 'chapter'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ flag = \"a\", "
                     "chapter = 1 }] }]\n"),
                 "condition requires exactly one of 'flag', 'variable' or 'chapter'");
    expect_error(
        one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ value = 1 }] }]\n"),
        "effect requires exactly one of 'flag', 'variable' or 'chapter'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ flag = \"a\", "
                     "chapter = 1 }] }]\n"),
                 "effect requires exactly one of 'flag', 'variable' or 'chapter'");

    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ flag = \"a\", "
                     "compare = \"equal\" }] }]\n"),
                 "unknown key 'compare'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ flag = 1 }] "
                     "}]\n"),
                 "expected a string");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ flag = \"a\", "
                     "value = 1 }] }]\n"),
                 "expected a boolean");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ flag = \"\" }] "
                     "}]\n"),
                 "empty condition or effect key");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ variable = "
                     "\"a\", compare = \"approx\", value = 1 }] }]\n"),
                 "unknown comparison 'approx'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ variable = "
                     "\"a\", compare = 1, value = 1 }] }]\n"),
                 "expected a string");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ variable = "
                     "\"a\", value = \"1\" }] }]\n"),
                 "expected an integer");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ variable = "
                     "\"a\" }] }]\n"),
                 "missing required key 'value'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ variable = "
                     "\"\", value = 1 }] }]\n"),
                 "empty condition or effect key");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", conditions = [{ chapter = "
                     "\"1\" }] }]\n"),
                 "expected an integer");

    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ flag = \"a\", "
                     "value = true }] }]\n"),
                 "unknown key 'value'");
    expect_error(
        one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ flag = \"a\", op = "
            "\"flip\" }] }]\n"),
        "unknown flag operation 'flip'");
    expect_error(
        one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ flag = \"a\", op = "
            "1 }] }]\n"),
        "expected a string");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ variable = \"a\", "
                     "op = \"increment\", value = 1 }] }]\n"),
                 "unknown variable operation 'increment'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ variable = \"a\" "
                     "}] }]\n"),
                 "missing required key 'value'");
    expect_error(one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ variable = \"\", "
                     "value = 1 }] }]\n"),
                 "empty condition or effect key");
    expect_error(
        one("id = \"start\"\nkind = \"branch\"\nedges = [{ target = \"start\", effects = [{ chapter = \"1\" }] "
            "}]\n"),
        "expected an integer");
}

TEST_CASE("dialogue parser accepts uncapped node and choice counts") {
    constexpr usize kNodes = 300;
    constexpr usize kChoices = 300;
    std::string source = R"(version = 1
id = "wide"
initial = "menu"
[[nodes]]
id = "menu"
kind = "choice"
prompt = "menu.prompt"
choices = [)";
    for (usize i = 0; i < kChoices; ++i) {
        if (i != 0) source += ", ";
        source +=
            R"({ id = "c)" + std::to_string(i) + R"(", text = "t)" + std::to_string(i) + R"(", next = "finish" })";
    }
    source += "]\n";
    for (usize i = 0; i < kNodes; ++i) {
        source += R"([[nodes]]
id = "n)" + std::to_string(i) +
                  R"("
kind = "line"
text = "t)" + std::to_string(i) +
                  R"("
next = "finish"
)";
    }
    source += R"([[nodes]]
id = "finish"
kind = "end"
ending = "wide.ending"
)";

    const auto story = parse_dialogue(source);
    REQUIRE(story.has_value());
    CHECK_EQ(story->nodes.size(), kNodes + 2u);
    const auto* menu = std::get_if<DialogueChoiceNode>(&story->nodes[0].body);
    REQUIRE(menu != nullptr);
    CHECK_EQ(menu->choices.size(), kChoices);
    CHECK_EQ(menu->choices.back().id, "c299");
}

} // namespace
