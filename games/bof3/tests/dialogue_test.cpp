#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>

#include <algorithm>
#include <doctest/doctest.h>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;

struct TextEntry {
    std::string locale;
    std::string key;
    std::string text;
};

struct Fixture {
    struct RecordedWrite {
        DialogueValueKind kind{};
        std::string key;
        bool flag{};
        i64 value{};
    };

    std::map<std::string, bool, std::less<>> flags;
    std::map<std::string, i64, std::less<>> variables;
    i64 chapter{};
    std::vector<TextEntry> texts;
    std::vector<RecordedWrite> writes;
    u64 commit_calls{};
    bool reject_commit{};
};

bool read_flag(void* user, std::string_view key, bool& out) noexcept {
    const auto& fixture = *static_cast<Fixture*>(user);
    const auto it = fixture.flags.find(key);
    if (it == fixture.flags.end()) return false;
    out = it->second;
    return true;
}

bool read_variable(void* user, std::string_view key, i64& out) noexcept {
    const auto& fixture = *static_cast<Fixture*>(user);
    const auto it = fixture.variables.find(key);
    if (it == fixture.variables.end()) return false;
    out = it->second;
    return true;
}

bool read_chapter(void* user, i64& out) noexcept {
    out = static_cast<Fixture*>(user)->chapter;
    return true;
}

bool commit_batch(void* user, std::span<const DialogueWrite> writes) noexcept {
    auto& fixture = *static_cast<Fixture*>(user);
    ++fixture.commit_calls;
    fixture.writes.clear();
    for (const auto& write : writes) {
        fixture.writes.push_back({write.kind, std::string(write.key), write.flag, write.value});
    }
    if (fixture.reject_commit) return false;
    for (const auto& write : writes) {
        if (write.kind == DialogueValueKind::Flag || write.kind == DialogueValueKind::Variable) {
            if (write.key.empty()) return false;
        } else if (write.kind != DialogueValueKind::Chapter) {
            return false;
        }
    }
    for (const auto& write : writes) {
        switch (write.kind) {
        case DialogueValueKind::Flag:
            fixture.flags[std::string(write.key)] = write.flag;
            break;
        case DialogueValueKind::Variable:
            fixture.variables[std::string(write.key)] = write.value;
            break;
        case DialogueValueKind::Chapter:
            fixture.chapter = write.value;
            break;
        default:
            return false;
        }
    }
    return true;
}

std::string_view resolve_text(void* user, std::string_view key, std::string_view locale) noexcept {
    for (const auto& entry : static_cast<Fixture*>(user)->texts) {
        if (std::string_view(entry.locale) == locale && std::string_view(entry.key) == key) return entry.text;
    }
    return {};
}

DialogueContext make_context(Fixture& fixture, std::string_view locale = "en") {
    DialogueContext context;
    context.user = &fixture;
    context.read_flag = read_flag;
    context.read_variable = read_variable;
    context.read_chapter = read_chapter;
    context.commit_batch = commit_batch;
    context.resolve_text = resolve_text;
    context.locale = locale;
    return context;
}

DialogueCondition flag_condition(std::string key, bool value = true) {
    return DialogueFlagCondition{.key = std::move(key), .value = value};
}

DialogueCondition variable_condition(std::string key, DialogueCompare compare, i64 value) {
    return DialogueVariableCondition{.key = std::move(key), .compare = compare, .value = value};
}

DialogueCondition chapter_condition(DialogueCompare compare, i64 value) {
    return DialogueChapterCondition{.compare = compare, .value = value};
}

DialogueEffect flag_effect(std::string key, DialogueFlagOp op) {
    return DialogueFlagEffect{.key = std::move(key), .op = op};
}

DialogueEffect variable_effect(std::string key, DialogueVariableOp op, i64 value) {
    return DialogueVariableEffect{.key = std::move(key), .op = op, .value = value};
}

DialogueEffect chapter_effect(i64 value) {
    return DialogueChapterEffect{.value = value};
}

DialogueNode line(std::string id, std::string text_key, std::string target, std::string speaker = {}) {
    return {.id = std::move(id),
            .body = DialogueLine{
                .speaker_key = std::move(speaker), .text_key = std::move(text_key), .target = std::move(target)}};
}

DialogueNode end(std::string id, std::string ending_key) {
    return {.id = std::move(id), .body = DialogueEnd{.ending_key = std::move(ending_key)}};
}

DialogueChoice choice(std::string id, std::string text_key, std::string target,
                      std::vector<DialogueCondition> conditions = {}, std::vector<DialogueEffect> effects = {}) {
    return {.id = std::move(id),
            .text_key = std::move(text_key),
            .conditions = std::move(conditions),
            .effects = std::move(effects),
            .target = std::move(target)};
}

DialogueNode choose(std::string id, std::string prompt_key, std::vector<DialogueChoice> choices) {
    return {.id = std::move(id),
            .body = DialogueChoiceNode{.prompt_key = std::move(prompt_key), .choices = std::move(choices)}};
}

DialogueNode branch(std::string id, std::vector<DialogueBranchEdge> edges) {
    return {.id = std::move(id), .body = DialogueBranch{.edges = std::move(edges)}};
}

DialogueBranchEdge edge(std::string target, std::vector<DialogueCondition> conditions = {},
                        std::vector<DialogueEffect> effects = {}) {
    return {.conditions = std::move(conditions), .effects = std::move(effects), .target = std::move(target)};
}

bool has_issue(const std::vector<DialogueDiagnostic>& diagnostics, DialogueIssue issue, std::string_view node = {},
               std::string_view choice = {}, std::string_view target = {}) {
    return std::ranges::any_of(diagnostics, [&](const DialogueDiagnostic& diagnostic) {
        if (diagnostic.issue != issue) return false;
        if (!node.empty() && diagnostic.node != node) return false;
        if (!choice.empty() && diagnostic.choice != choice) return false;
        if (!target.empty() && diagnostic.target != target) return false;
        return true;
    });
}

DialogueStory basic_link_story() {
    DialogueStory story;
    story.id = "links";
    story.initial = "line";
    story.nodes.push_back(line("line", "line.key", "pick"));
    story.nodes.push_back(
        choose("pick", "pick.key",
               {choice("go", "choice.go", "done", {}, {variable_effect("count", DialogueVariableOp::Add, 1)})}));
    story.nodes.push_back(end("done", "ending.key"));
    return story;
}

TEST_CASE("Dialogue validation reports malformed identifiers and references") {
    DialogueStory story;
    story.initial = "missing";
    story.nodes.push_back(line("line", "", "nowhere"));
    story.nodes.push_back(choose("dup", "", {}));
    story.nodes.push_back(
        choose("pick", "pick.key",
               {choice("", "", "absent"), choice("same", "key.a", "dup", {flag_condition("")}),
                choice("same", "key.b", "dup", {}, {variable_effect("", DialogueVariableOp::Set, 1)})}));
    story.nodes.push_back(branch("dup", {edge("gone", {variable_condition("", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(branch("empty.branch", {}));
    story.nodes.push_back(end("end", ""));
    story.nodes.push_back(end("", "ending.key"));

    const auto diagnostics = validate(story);
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyStoryId));
    CHECK(has_issue(diagnostics, DialogueIssue::DuplicateNodeId, "dup"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyNodeId));
    CHECK(has_issue(diagnostics, DialogueIssue::MissingInitial, {}, {}, "missing"));
    CHECK(has_issue(diagnostics, DialogueIssue::MissingTarget, "line", {}, "nowhere"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyTextKey, "line"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyTextKey, "dup"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyChoiceList, "dup"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyChoiceId, "pick"));
    CHECK(has_issue(diagnostics, DialogueIssue::DuplicateChoiceId, "pick", "same"));
    CHECK(has_issue(diagnostics, DialogueIssue::MissingTarget, "pick", "", "absent"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyKey, "pick", "same"));
    CHECK(has_issue(diagnostics, DialogueIssue::MissingTarget, "dup", {}, "gone"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyBranch, "empty.branch"));
    CHECK(has_issue(diagnostics, DialogueIssue::EmptyEndingKey, "end"));
    DialogueStory empty_initial;
    empty_initial.id = "empty.initial";
    CHECK(has_issue(validate(empty_initial), DialogueIssue::EmptyInitial));

    Fixture fixture;
    DialogueRunner runner(story, make_context(fixture));
    CHECK_FALSE(runner.valid());
    CHECK_FALSE(runner.diagnostics().empty());
    CHECK_FALSE(runner.start());
    CHECK(runner.frame().status == DialogueStatus::Blocked);
    CHECK(runner.blocked() == DialogueBlock::MalformedStory);
    CHECK(runner.frame().kind == DialogueNodeKind::None);
    CHECK(runner.cursor().status == DialogueStatus::Blocked);
    CHECK_FALSE(runner.resume({.story = "links", .node = "line", .status = DialogueStatus::Active}));

    const DialogueStory valid = basic_link_story();
    CHECK(validate(valid).empty());
    DialogueRunner valid_runner(valid, make_context(fixture));
    CHECK(valid_runner.valid());
    CHECK(valid_runner.diagnostics().empty());
    CHECK(valid_runner.start());
    CHECK(valid_runner.frame().status == DialogueStatus::Active);
    CHECK(valid_runner.frame().node_id == "line");
}

TEST_CASE("Dialogue choice guards distinguish available, unavailable and invalid") {
    DialogueStory story;
    story.id = "guards";
    story.initial = "pick";
    story.nodes.push_back(choose(
        "pick", "pick.prompt",
        {choice("ready", "choice.ready", "done", {flag_condition("ready", true)}),
         choice("locked", "choice.locked", "done", {flag_condition("locked", true)}),
         choice("score", "choice.score", "done", {variable_condition("score", DialogueCompare::GreaterEqual, 10)}),
         choice("broken.var", "choice.broken.var", "done", {variable_condition("missing", DialogueCompare::Equal, 0)}),
         choice("broken.flag", "choice.broken.flag", "done", {flag_condition("missing")}),
         choice("and.false", "choice.and.false", "done",
                {variable_condition("score", DialogueCompare::GreaterEqual, 10),
                 variable_condition("score", DialogueCompare::Less, 0)}),
         choice("and.invalid", "choice.and.invalid", "done",
                {flag_condition("ready", false), variable_condition("missing", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(end("done", "ending.key"));

    Fixture fixture;
    fixture.flags["ready"] = true;
    fixture.flags["locked"] = false;
    fixture.variables["score"] = 12;
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());
    const auto& frame = runner.frame();
    REQUIRE(frame.status == DialogueStatus::Active);
    CHECK(frame.kind == DialogueNodeKind::Choice);
    CHECK(frame.node_id == "pick");
    CHECK(frame.text_key == "pick.prompt");
    REQUIRE(frame.choices.size() == 7);
    CHECK(frame.choices[0].id == "ready");
    CHECK(frame.choices[0].state == DialogueChoiceState::Available);
    CHECK(frame.choices[1].state == DialogueChoiceState::Unavailable);
    CHECK(frame.choices[2].state == DialogueChoiceState::Available);
    CHECK(frame.choices[3].state == DialogueChoiceState::Invalid);
    CHECK(frame.choices[4].state == DialogueChoiceState::Invalid);
    CHECK(frame.choices[5].state == DialogueChoiceState::Unavailable);
    CHECK(frame.choices[6].state == DialogueChoiceState::Invalid);

    const auto saved = runner.cursor();
    CHECK_FALSE(runner.choose("absent"));
    CHECK(runner.status() == DialogueStatus::Active);
    CHECK(runner.cursor() == saved);
    CHECK_FALSE(runner.choose("locked"));
    CHECK(runner.status() == DialogueStatus::Active);
    CHECK(runner.cursor() == saved);
    CHECK(runner.choose("ready"));
    CHECK(fixture.commit_calls == 0);
    CHECK(runner.status() == DialogueStatus::Ended);
    CHECK(runner.frame().ending_key == "ending.key");

    REQUIRE(runner.start());
    fixture.flags["locked"] = true;
    fixture.variables["score"] = 1;
    REQUIRE(runner.refresh());
    CHECK(runner.frame().choices[1].state == DialogueChoiceState::Available);
    CHECK(runner.frame().choices[2].state == DialogueChoiceState::Unavailable);
    CHECK_FALSE(runner.choose("broken.var"));
    CHECK(runner.status() == DialogueStatus::Blocked);
    CHECK(runner.blocked() == DialogueBlock::InvalidCondition);
    CHECK(runner.cursor().node == "pick");
    CHECK(fixture.commit_calls == 0);
}

TEST_CASE("Dialogue choice and branch effects stage over prior writes and commit once") {
    DialogueStory story;
    story.id = "chain";
    story.initial = "hub";
    story.nodes.push_back(
        choose("hub", "hub.prompt",
               {choice("take", "choice.take", "check",
                       {flag_condition("allowed", true), variable_condition("score", DialogueCompare::GreaterEqual, 10),
                        chapter_condition(DialogueCompare::GreaterEqual, 2)},
                       {variable_effect("score", DialogueVariableOp::Add, 5),
                        flag_effect("brave", DialogueFlagOp::Toggle), chapter_effect(3)})}));
    story.nodes.push_back(branch("check", {edge("second", {variable_condition("score", DialogueCompare::Equal, 15)},
                                                {variable_effect("score", DialogueVariableOp::Subtract, 4),
                                                 flag_effect("seen", DialogueFlagOp::Set)}),
                                           edge("done", {variable_condition("missing", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(
        branch("second", {edge("say",
                               {variable_condition("score", DialogueCompare::Equal, 11), flag_condition("brave", true),
                                chapter_condition(DialogueCompare::Equal, 3)},
                               {variable_effect("other", DialogueVariableOp::Set, -7)})}));
    story.nodes.push_back(line("say", "line.hello", "done", "npc"));
    story.nodes.push_back(end("done", "ending.done"));

    Fixture fixture;
    fixture.flags["allowed"] = true;
    fixture.flags["brave"] = false;
    fixture.flags["seen"] = false;
    fixture.variables["score"] = 10;
    fixture.variables["other"] = 1;
    fixture.chapter = 2;
    fixture.texts.push_back({"en", "hub.prompt", "What now?"});
    fixture.texts.push_back({"en", "line.hello", "Hello there."});
    fixture.texts.push_back({"en", "ending.done", "Done."});
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());
    REQUIRE(runner.choose("take"));
    CHECK(runner.status() == DialogueStatus::Active);
    CHECK(runner.frame().node_id == "say");
    CHECK(runner.frame().text_key == "line.hello");
    CHECK(runner.frame().text == "Hello there.");
    CHECK(runner.frame().text_resolved);
    CHECK(runner.frame().speaker_key == "npc");
    CHECK(runner.frame().speaker == "npc");
    CHECK_FALSE(runner.frame().speaker_resolved);
    CHECK(fixture.commit_calls == 1);
    REQUIRE(fixture.writes.size() == 5);
    CHECK(fixture.writes[0].kind == DialogueValueKind::Variable);
    CHECK(fixture.writes[0].key == "score");
    CHECK(fixture.writes[0].value == 11);
    CHECK(fixture.writes[1].kind == DialogueValueKind::Flag);
    CHECK(fixture.writes[1].key == "brave");
    CHECK(fixture.writes[1].flag);
    CHECK(fixture.writes[2].kind == DialogueValueKind::Chapter);
    CHECK(fixture.writes[2].value == 3);
    CHECK(fixture.writes[3].kind == DialogueValueKind::Flag);
    CHECK(fixture.writes[3].key == "seen");
    CHECK(fixture.writes[3].flag);
    CHECK(fixture.writes[4].kind == DialogueValueKind::Variable);
    CHECK(fixture.writes[4].key == "other");
    CHECK(fixture.writes[4].value == -7);
    CHECK(fixture.variables["score"] == 11);
    CHECK(fixture.variables["other"] == -7);
    CHECK(fixture.flags["brave"]);
    CHECK(fixture.flags["seen"]);
    CHECK(fixture.chapter == 3);

    CHECK_FALSE(runner.choose("take"));
    CHECK(runner.status() == DialogueStatus::Active);
    CHECK(runner.frame().node_id == "say");
    CHECK(fixture.commit_calls == 1);
    CHECK(runner.advance());
    CHECK(runner.status() == DialogueStatus::Ended);
    CHECK(runner.frame().kind == DialogueNodeKind::End);
    CHECK(runner.frame().ending_key == "ending.done");
    CHECK(runner.frame().text == "Done.");
    CHECK(runner.frame().text_resolved);
    CHECK_FALSE(runner.advance());
    CHECK(runner.status() == DialogueStatus::Ended);
}

TEST_CASE("Dialogue invalid effects and rejected commits leave world state untouched") {
    DialogueStory story;
    story.id = "atomic";
    story.initial = "fork";
    story.nodes.push_back(
        choose("fork", "fork.prompt",
               {choice("bad.ref", "choice.bad.ref", "done", {},
                       {variable_effect("good", DialogueVariableOp::Set, 99),
                        variable_effect("missing", DialogueVariableOp::Add, 1)}),
                choice("overflow.add", "choice.overflow.add", "done", {},
                       {variable_effect("good", DialogueVariableOp::Set, 99),
                        variable_effect("max", DialogueVariableOp::Add, 1)}),
                choice("overflow.min", "choice.overflow.min", "done", {},
                       {variable_effect("min", DialogueVariableOp::Add, -1)}),
                choice("overflow.sub", "choice.overflow.sub", "done", {},
                       {variable_effect("zero", DialogueVariableOp::Subtract, std::numeric_limits<i64>::min())}),
                choice("reject", "choice.reject", "done", {}, {flag_effect("gate", DialogueFlagOp::Set)})}));
    story.nodes.push_back(line("done", "done.key", "end"));
    story.nodes.push_back(end("end", "ending.key"));

    const auto verify_unchanged = [](const Fixture& fixture) {
        CHECK(fixture.variables.at("good") == 1);
        CHECK(fixture.variables.at("max") == std::numeric_limits<i64>::max());
        CHECK(fixture.variables.at("min") == std::numeric_limits<i64>::min());
        CHECK(fixture.variables.at("zero") == 0);
        CHECK_FALSE(fixture.flags.at("gate"));
    };

    Fixture fixture;
    fixture.variables["good"] = 1;
    fixture.variables["max"] = std::numeric_limits<i64>::max();
    fixture.variables["min"] = std::numeric_limits<i64>::min();
    fixture.variables["zero"] = 0;
    fixture.flags["gate"] = false;
    DialogueRunner runner(story, make_context(fixture));
    for (const std::string_view name : {"bad.ref", "overflow.add", "overflow.min", "overflow.sub"}) {
        REQUIRE(runner.start());
        CHECK_FALSE(runner.choose(name));
        CHECK(runner.status() == DialogueStatus::Blocked);
        CHECK(runner.blocked() == DialogueBlock::InvalidEffect);
        CHECK(runner.cursor().node == "fork");
        CHECK(fixture.commit_calls == 0);
        verify_unchanged(fixture);
    }

    fixture.reject_commit = true;
    REQUIRE(runner.start());
    CHECK_FALSE(runner.choose("reject"));
    CHECK(runner.status() == DialogueStatus::Blocked);
    CHECK(runner.blocked() == DialogueBlock::CommitFailed);
    CHECK(fixture.commit_calls == 1);
    verify_unchanged(fixture);

    DialogueContext missing_commit = make_context(fixture);
    missing_commit.commit_batch = nullptr;
    DialogueRunner without_commit(story, missing_commit);
    REQUIRE(without_commit.start());
    CHECK_FALSE(without_commit.choose("bad.ref"));
    CHECK(without_commit.blocked() == DialogueBlock::InvalidEffect);
    CHECK(fixture.commit_calls == 1);
}

TEST_CASE("Dialogue bounds branch traversal and reports blocked exits") {
    DialogueStory loop;
    loop.id = "loop";
    loop.initial = "spin";
    loop.nodes.push_back(branch("spin", {edge("spin", {},
                                              {variable_effect("counter", DialogueVariableOp::Add, 1),
                                               flag_effect("seen", DialogueFlagOp::Toggle)})}));

    Fixture fixture;
    fixture.variables["counter"] = 5;
    fixture.flags["seen"] = false;
    DialogueContext context = make_context(fixture);
    context.max_branch_steps = 8;
    DialogueRunner runner(loop, context);
    REQUIRE(runner.valid());
    CHECK_FALSE(runner.start());
    CHECK(runner.status() == DialogueStatus::Blocked);
    CHECK(runner.blocked() == DialogueBlock::BranchStepLimit);
    CHECK(runner.frame().node_id == "spin");
    CHECK(runner.cursor() == (DialogueCursor{.story = "loop",
                                             .node = "spin",
                                             .status = DialogueStatus::Blocked,
                                             .blocked = DialogueBlock::BranchStepLimit}));
    CHECK(fixture.commit_calls == 0);
    CHECK(fixture.variables.at("counter") == 5);
    CHECK_FALSE(fixture.flags.at("seen"));

    DialogueStory empty;
    empty.id = "no.branch";
    empty.initial = "pick";
    empty.nodes.push_back(branch("pick", {edge("done", {flag_condition("never", true)})}));
    empty.nodes.push_back(end("done", "ending"));
    Fixture blocked;
    blocked.flags["never"] = false;
    DialogueRunner blocked_runner(empty, make_context(blocked));
    CHECK_FALSE(blocked_runner.start());
    CHECK(blocked_runner.blocked() == DialogueBlock::NoBranch);
    CHECK(blocked_runner.frame().node_id == "pick");
    CHECK(blocked.commit_calls == 0);

    DialogueStory chain;
    chain.id = "branch.chain";
    chain.initial = "first";
    chain.nodes.push_back(branch("first", {edge("second")}));
    chain.nodes.push_back(branch("second", {edge("done")}));
    chain.nodes.push_back(end("done", "ending"));
    Fixture chain_fixture;
    DialogueContext one_step = make_context(chain_fixture);
    one_step.max_branch_steps = 1;
    DialogueRunner limited(chain, one_step);
    CHECK_FALSE(limited.start());
    CHECK(limited.blocked() == DialogueBlock::BranchStepLimit);
    CHECK(limited.frame().node_id == "second");
    DialogueContext two_steps = make_context(chain_fixture);
    two_steps.max_branch_steps = 2;
    DialogueRunner exact(chain, two_steps);
    CHECK(exact.start());
    CHECK(exact.status() == DialogueStatus::Ended);
    CHECK(exact.frame().ending_key == "ending");
}

TEST_CASE("Dialogue cursor round-trips active, ended and blocked frames") {
    DialogueStory story;
    story.id = "cursor.story";
    story.initial = "intro";
    story.nodes.push_back(line("intro", "line.intro", "pick"));
    story.nodes.push_back(choose(
        "pick", "pick.key",
        {choice("go", "choice.go", "done", {}, {variable_effect("count", DialogueVariableOp::Add, 1)}),
         choice("broken", "choice.broken", "done", {variable_condition("missing", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(end("done", "ending.key"));

    Fixture fixture;
    fixture.variables["count"] = 0;
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());
    const DialogueCursor active_line = runner.cursor();
    CHECK(active_line == (DialogueCursor{.story = "cursor.story", .node = "intro", .status = DialogueStatus::Active}));

    DialogueRunner restored(story, make_context(fixture));
    REQUIRE(restored.resume(active_line));
    CHECK(restored.status() == DialogueStatus::Active);
    CHECK(restored.frame().node_id == "intro");
    CHECK(restored.frame().text_key == "line.intro");
    CHECK(fixture.commit_calls == 0);
    REQUIRE(restored.advance());
    const DialogueCursor active_choice = restored.cursor();
    CHECK(active_choice.node == "pick");
    CHECK(active_choice.status == DialogueStatus::Active);

    DialogueRunner second(story, make_context(fixture));
    REQUIRE(second.resume(active_choice));
    CHECK(second.frame().kind == DialogueNodeKind::Choice);
    CHECK(second.frame().choices.size() == 2);
    REQUIRE(second.choose("go"));
    CHECK(second.status() == DialogueStatus::Ended);
    CHECK(fixture.commit_calls == 1);
    CHECK(fixture.variables.at("count") == 1);
    const DialogueCursor ended = second.cursor();
    CHECK(ended == (DialogueCursor{.story = "cursor.story", .node = "done", .status = DialogueStatus::Ended}));

    DialogueRunner third(story, make_context(fixture));
    REQUIRE(third.resume(ended));
    CHECK(third.status() == DialogueStatus::Ended);
    CHECK(third.frame().ending_key == "ending.key");
    CHECK(third.frame().text_key == "ending.key");
    CHECK(fixture.commit_calls == 1);

    DialogueRunner blocked_runner(story, make_context(fixture));
    REQUIRE(blocked_runner.start());
    REQUIRE(blocked_runner.advance());
    CHECK_FALSE(blocked_runner.choose("broken"));
    CHECK(blocked_runner.status() == DialogueStatus::Blocked);
    CHECK(blocked_runner.blocked() == DialogueBlock::InvalidCondition);
    const DialogueCursor blocked = blocked_runner.cursor();
    CHECK(blocked.node == "pick");
    CHECK(blocked.blocked == DialogueBlock::InvalidCondition);

    DialogueRunner blocked_restored(story, make_context(fixture));
    REQUIRE(blocked_restored.resume(blocked));
    CHECK(blocked_restored.status() == DialogueStatus::Blocked);
    CHECK(blocked_restored.blocked() == DialogueBlock::InvalidCondition);
    CHECK(blocked_restored.frame().node_id == "pick");
    CHECK_FALSE(blocked_restored.advance());
    CHECK_FALSE(blocked_restored.choose("go"));
    CHECK(blocked_restored.cursor() == blocked);

    DialogueRunner steady(story, make_context(fixture));
    REQUIRE(steady.start());
    const DialogueCursor saved = steady.cursor();
    CHECK_FALSE(steady.resume({.story = "other", .node = "intro", .status = DialogueStatus::Active}));
    CHECK_FALSE(steady.resume({.story = "cursor.story", .node = "absent", .status = DialogueStatus::Active}));
    CHECK_FALSE(steady.resume({.story = "cursor.story", .node = "intro", .status = DialogueStatus::Ended}));
    CHECK_FALSE(steady.resume(
        {.story = "cursor.story", .node = "intro", .status = DialogueStatus::Blocked, .blocked = DialogueBlock::None}));
    CHECK_FALSE(steady.resume({.story = "cursor.story", .node = "", .status = DialogueStatus::Active}));
    CHECK_FALSE(steady.resume({}));
    CHECK(steady.status() == DialogueStatus::Active);
    CHECK(steady.cursor() == saved);
    CHECK(steady.refresh());
    CHECK(steady.frame().node_id == "intro");
}

TEST_CASE("Dialogue resolves heterogeneous localizations with stable key fallback") {
    DialogueStory story;
    story.id = "loc";
    story.initial = "greet";
    story.nodes.push_back(line("greet", "greet.hello", "pick", "actor.ryu"));
    story.nodes.push_back(
        choose("pick", "pick.prompt", {choice("yes", "choice.yes", "done"), choice("maybe", "choice.maybe", "done")}));
    story.nodes.push_back(end("done", "ending.peace"));

    std::string long_japanese;
    for (int i = 0; i < 120; ++i) long_japanese += "こんにちは";
    Fixture fixture;
    fixture.texts.push_back({"en", "greet.hello", "Hello"});
    fixture.texts.push_back({"en", "actor.ryu", "Ryu"});
    fixture.texts.push_back({"en", "pick.prompt", "Yes or no?"});
    fixture.texts.push_back({"en", "choice.yes", "Yes"});
    fixture.texts.push_back({"en", "choice.maybe", "Maybe"});
    fixture.texts.push_back({"en", "ending.peace", "Peace at last."});
    fixture.texts.push_back({"ja", "greet.hello", long_japanese});
    fixture.texts.push_back({"ja", "actor.ryu", "リュウ"});
    fixture.texts.push_back({"ja", "pick.prompt", "選んでください"});
    fixture.texts.push_back({"ja", "choice.yes", ""});
    fixture.texts.push_back({"fr", "greet.hello", "Bonjour"});

    {
        DialogueRunner runner(story, make_context(fixture, "en"));
        REQUIRE(runner.start());
        CHECK(runner.frame().text == "Hello");
        CHECK(runner.frame().text_resolved);
        CHECK(runner.frame().speaker == "Ryu");
        CHECK(runner.frame().speaker_resolved);
        REQUIRE(runner.advance());
        CHECK(runner.frame().text == "Yes or no?");
        REQUIRE(runner.frame().choices.size() == 2);
        CHECK(runner.frame().choices[0].text == "Yes");
        CHECK(runner.frame().choices[0].resolved);
        CHECK(runner.frame().choices[1].text == "Maybe");
        CHECK(runner.frame().choices[1].resolved);
        REQUIRE(runner.choose("yes"));
        CHECK(runner.frame().text == "Peace at last.");
        CHECK(runner.frame().text_resolved);
    }
    {
        DialogueRunner runner(story, make_context(fixture, "ja"));
        REQUIRE(runner.start());
        CHECK(runner.frame().text == long_japanese);
        CHECK(runner.frame().text.size() > 255);
        CHECK(runner.frame().text_resolved);
        CHECK(runner.frame().speaker == "リュウ");
        REQUIRE(runner.advance());
        CHECK(runner.frame().text == "選んでください");
        CHECK(runner.frame().choices[0].text == "choice.yes");
        CHECK_FALSE(runner.frame().choices[0].resolved);
        CHECK(runner.frame().choices[0].text_key == "choice.yes");
        CHECK(runner.frame().choices[1].text == "choice.maybe");
        CHECK_FALSE(runner.frame().choices[1].resolved);
        REQUIRE(runner.choose("yes"));
        CHECK(runner.frame().ending_key == "ending.peace");
        CHECK(runner.frame().text_key == "ending.peace");
        CHECK(runner.frame().text == "ending.peace");
        CHECK_FALSE(runner.frame().text_resolved);
    }
    {
        DialogueRunner runner(story, make_context(fixture, "xx"));
        REQUIRE(runner.start());
        CHECK(runner.frame().text == "greet.hello");
        CHECK_FALSE(runner.frame().text_resolved);
        CHECK(runner.frame().speaker == "actor.ryu");
        CHECK_FALSE(runner.frame().speaker_resolved);
        CHECK(runner.frame().text_key == "greet.hello");
        CHECK(runner.frame().speaker_key == "actor.ryu");
    }
    {
        DialogueContext no_text = make_context(fixture, "en");
        no_text.resolve_text = nullptr;
        DialogueRunner runner(story, no_text);
        REQUIRE(runner.start());
        CHECK(runner.frame().text == "greet.hello");
        CHECK_FALSE(runner.frame().text_resolved);
        CHECK(runner.frame().speaker == "actor.ryu");
    }
}

TEST_CASE("Dialogue keeps signed comparisons and all condition kinds exact") {
    DialogueStory story;
    story.id = "conditions";
    story.initial = "pick";
    story.nodes.push_back(choose(
        "pick", "pick.prompt",
        {choice("eq", "c.eq", "done", {variable_condition("neg", DialogueCompare::Equal, -5)}),
         choice("ne", "c.ne", "done", {variable_condition("neg", DialogueCompare::NotEqual, -5)}),
         choice("lt", "c.lt", "done", {variable_condition("neg", DialogueCompare::Less, -4)}),
         choice("le", "c.le", "done", {variable_condition("neg", DialogueCompare::LessEqual, -5)}),
         choice("gt", "c.gt", "done", {variable_condition("neg", DialogueCompare::Greater, -6)}),
         choice("ge", "c.ge", "done", {variable_condition("neg", DialogueCompare::GreaterEqual, -5)}),
         choice("flag.false", "c.flag.false", "done", {flag_condition("on")}),
         choice("flag.off", "c.flag.off", "done", {flag_condition("off", false)}),
         choice("chapter.eq", "c.chapter.eq", "done", {chapter_condition(DialogueCompare::Equal, -2)}),
         choice("chapter.lt", "c.chapter.lt", "done", {chapter_condition(DialogueCompare::Less, -2)}),
         choice("chapter.ge", "c.chapter.ge", "done", {chapter_condition(DialogueCompare::GreaterEqual, -2)}),
         choice("flag.missing", "c.flag.missing", "done", {flag_condition("missing")}),
         choice("var.missing", "c.var.missing", "done", {variable_condition("missing", DialogueCompare::Equal, 0)}),
         choice("min", "c.min", "done",
                {variable_condition("min", DialogueCompare::LessEqual, std::numeric_limits<i64>::min())}),
         choice("max", "c.max", "done",
                {variable_condition("max", DialogueCompare::GreaterEqual, std::numeric_limits<i64>::max())})}));
    story.nodes.push_back(end("done", "ending"));

    Fixture fixture;
    fixture.variables["neg"] = -5;
    fixture.variables["min"] = std::numeric_limits<i64>::min();
    fixture.variables["max"] = std::numeric_limits<i64>::max();
    fixture.flags["on"] = true;
    fixture.flags["off"] = false;
    fixture.chapter = -2;
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());
    const auto& choices = runner.frame().choices;
    REQUIRE(choices.size() == 15);
    const auto check = [&](std::string_view id, DialogueChoiceState state) {
        for (const auto& view : choices) {
            if (view.id == id) {
                CHECK(view.state == state);
                return;
            }
        }
        FAIL("missing choice");
    };
    check("eq", DialogueChoiceState::Available);
    check("ne", DialogueChoiceState::Unavailable);
    check("lt", DialogueChoiceState::Available);
    check("le", DialogueChoiceState::Available);
    check("gt", DialogueChoiceState::Available);
    check("ge", DialogueChoiceState::Available);
    check("flag.false", DialogueChoiceState::Available);
    check("flag.off", DialogueChoiceState::Available);
    check("chapter.eq", DialogueChoiceState::Available);
    check("chapter.lt", DialogueChoiceState::Unavailable);
    check("chapter.ge", DialogueChoiceState::Available);
    check("flag.missing", DialogueChoiceState::Invalid);
    check("var.missing", DialogueChoiceState::Invalid);
    check("min", DialogueChoiceState::Available);
    check("max", DialogueChoiceState::Available);

    DialogueContext no_chapter = make_context(fixture);
    no_chapter.read_chapter = nullptr;
    DialogueRunner missing_chapter(story, no_chapter);
    REQUIRE(missing_chapter.start());
    for (const auto& view : missing_chapter.frame().choices) {
        if (view.id == "chapter.eq" || view.id == "chapter.lt" || view.id == "chapter.ge") {
            CHECK(view.state == DialogueChoiceState::Invalid);
        }
    }
}

TEST_CASE("Dialogue handles over 255 nodes, choices and long UTF-8 keys") {
    std::string long_key = "line.";
    for (int i = 0; i < 100; ++i) long_key += "龍";
    long_key += ".end";

    DialogueStory wide;
    wide.id = "wide";
    wide.initial = "root";
    std::vector<DialogueChoice> choices;
    choices.reserve(300);
    for (usize i = 0; i < 300; ++i) {
        const std::string suffix = std::to_string(i);
        wide.nodes.push_back(end("end." + suffix, i == 299 ? long_key : "ending." + suffix));
        choices.push_back(choice("choice." + suffix, "text." + suffix, "end." + suffix, {},
                                 {variable_effect("picked", DialogueVariableOp::Set, static_cast<i64>(i))}));
    }
    wide.nodes.push_back(choose("root", "prompt.wide", std::move(choices)));
    CHECK(validate(wide).empty());

    Fixture fixture;
    fixture.variables["picked"] = 0;
    fixture.texts.push_back({"en", long_key, "A very long ending translation " + long_key});
    DialogueRunner runner(wide, make_context(fixture));
    REQUIRE(runner.start());
    REQUIRE(runner.frame().choices.size() == 300);
    CHECK(runner.frame().choices.front().id == "choice.0");
    CHECK(runner.frame().choices.back().id == "choice.299");
    CHECK(runner.frame().choices.back().text_key == "text.299");
    REQUIRE(runner.choose("choice.299"));
    CHECK(runner.status() == DialogueStatus::Ended);
    CHECK(runner.frame().node_id == "end.299");
    CHECK(runner.frame().ending_key == long_key);
    CHECK(runner.frame().text_key == long_key);
    CHECK(runner.frame().text == "A very long ending translation " + long_key);
    CHECK(fixture.commit_calls == 1);
    REQUIRE(fixture.writes.size() == 1);
    CHECK(fixture.writes[0].key == "picked");
    CHECK(fixture.writes[0].value == 299);
    CHECK(fixture.variables.at("picked") == 299);

    DialogueStory chain;
    chain.id = "chain";
    chain.initial = "l0";
    for (usize i = 0; i < 260; ++i) {
        const std::string next = i == 259 ? "end" : "l" + std::to_string(i + 1);
        chain.nodes.push_back(line("l" + std::to_string(i), "text." + std::to_string(i), next));
    }
    chain.nodes.push_back(end("end", "finished"));
    CHECK(validate(chain).empty());
    Fixture chain_fixture;
    DialogueRunner chain_runner(chain, make_context(chain_fixture));
    REQUIRE(chain_runner.start());
    for (usize i = 0; i < 260; ++i) {
        CHECK(chain_runner.frame().node_id == "l" + std::to_string(i));
        CHECK(chain_runner.frame().text_key == "text." + std::to_string(i));
        REQUIRE(chain_runner.advance());
    }
    CHECK(chain_runner.status() == DialogueStatus::Ended);
    CHECK(chain_runner.frame().ending_key == "finished");
    CHECK(chain_fixture.commit_calls == 0);
}

bool parse_slot(std::string_view key, std::string_view prefix, usize& out) noexcept {
    if (!key.starts_with(prefix)) return false;
    key.remove_prefix(prefix.size());
    if (key.empty()) return false;
    usize value = 0;
    for (const char c : key) {
        if (c < '0' || c > '9') return false;
        const auto digit = static_cast<usize>(c - '0');
        if (value > (std::numeric_limits<usize>::max() - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

struct ScenarioAdapter {
    ScenarioState state;
    u64 commit_calls{};
    bool reject{};
};

bool scenario_read_flag(void* user, std::string_view key, bool& out) noexcept {
    const auto& adapter = *static_cast<ScenarioAdapter*>(user);
    usize bit = 0;
    if (!parse_slot(key, "flag.", bit) || bit >= 32) return false;
    out = ((adapter.state.flags >> static_cast<unsigned>(bit)) & 1u) != 0u;
    return true;
}

bool scenario_read_variable(void* user, std::string_view key, i64& out) noexcept {
    const auto& adapter = *static_cast<ScenarioAdapter*>(user);
    usize slot = 0;
    if (!parse_slot(key, "var.", slot) || slot >= adapter.state.variables.size()) return false;
    out = adapter.state.variables[slot];
    return true;
}

bool scenario_read_chapter(void* user, i64& out) noexcept {
    out = static_cast<ScenarioAdapter*>(user)->state.scenario_id;
    return true;
}

bool scenario_commit(void* user, std::span<const DialogueWrite> writes) noexcept {
    auto& adapter = *static_cast<ScenarioAdapter*>(user);
    ++adapter.commit_calls;
    if (adapter.reject) return false;
    auto variables = adapter.state.variables;
    auto flags = adapter.state.flags;
    auto scenario = adapter.state.scenario_id;
    for (const auto& write : writes) {
        switch (write.kind) {
        case DialogueValueKind::Flag: {
            usize bit = 0;
            if (!parse_slot(write.key, "flag.", bit) || bit >= 32) return false;
            const auto mask = static_cast<u32>(1u) << static_cast<unsigned>(bit);
            flags = write.flag ? (flags | mask) : (flags & ~mask);
            break;
        }
        case DialogueValueKind::Variable: {
            usize slot = 0;
            if (!parse_slot(write.key, "var.", slot) || slot >= variables.size()) return false;
            if (write.value < std::numeric_limits<i32>::min() || write.value > std::numeric_limits<i32>::max()) {
                return false;
            }
            variables[slot] = static_cast<i32>(write.value);
            break;
        }
        case DialogueValueKind::Chapter:
            if (write.value < std::numeric_limits<i32>::min() || write.value > std::numeric_limits<i32>::max()) {
                return false;
            }
            scenario = static_cast<i32>(write.value);
            break;
        default:
            return false;
        }
    }
    adapter.state.variables = std::move(variables);
    adapter.state.flags = flags;
    adapter.state.scenario_id = scenario;
    return true;
}

TEST_CASE("Dialogue adapts ScenarioState signed variables and flags via callbacks") {
    DialogueStory story;
    story.id = "scenario";
    story.initial = "pick";
    story.nodes.push_back(choose(
        "pick", "pick.key",
        {choice("ok", "choice.ok", "done",
                {flag_condition("flag.5", true), variable_condition("var.2", DialogueCompare::Less, 0),
                 chapter_condition(DialogueCompare::LessEqual, -4)},
                {variable_effect("var.2", DialogueVariableOp::Add, -3), flag_effect("flag.5", DialogueFlagOp::Toggle),
                 flag_effect("flag.0", DialogueFlagOp::Set), chapter_effect(-1)}),
         choice("bad.slot", "choice.bad.slot", "done", {},
                {variable_effect("var.0", DialogueVariableOp::Set, 77),
                 variable_effect("var.99", DialogueVariableOp::Set, 1)})}));
    story.nodes.push_back(line("done", "line.done", "end"));
    story.nodes.push_back(end("end", "ending"));

    ScenarioAdapter adapter;
    adapter.state.scenario_id = -4;
    adapter.state.flags = 0x22u;
    adapter.state.variables = {-10, 5, -7, 42};
    DialogueContext context;
    context.user = &adapter;
    context.read_flag = scenario_read_flag;
    context.read_variable = scenario_read_variable;
    context.read_chapter = scenario_read_chapter;
    context.commit_batch = scenario_commit;
    DialogueRunner runner(story, context);
    REQUIRE(runner.start());
    REQUIRE(runner.frame().choices.size() == 2);
    CHECK(runner.frame().choices[0].state == DialogueChoiceState::Available);

    CHECK_FALSE(runner.choose("bad.slot"));
    CHECK(runner.status() == DialogueStatus::Blocked);
    CHECK(runner.blocked() == DialogueBlock::InvalidEffect);
    CHECK(adapter.commit_calls == 0);
    CHECK(adapter.state.variables == std::vector<i32>{-10, 5, -7, 42});

    REQUIRE(runner.start());
    REQUIRE(runner.choose("ok"));
    CHECK(runner.status() == DialogueStatus::Active);
    CHECK(runner.frame().node_id == "done");
    CHECK(adapter.commit_calls == 1);
    CHECK(adapter.state.variables == std::vector<i32>{-10, 5, -10, 42});
    CHECK(adapter.state.flags == 0x3u);
    CHECK(adapter.state.scenario_id == -1);
    REQUIRE(runner.advance());
    CHECK(runner.status() == DialogueStatus::Ended);
    CHECK(adapter.commit_calls == 1);

    adapter.reject = true;
    adapter.state.flags = 0x20u;
    adapter.state.scenario_id = -4;
    REQUIRE(runner.start());
    CHECK_FALSE(runner.choose("ok"));
    CHECK(runner.blocked() == DialogueBlock::CommitFailed);
    CHECK(adapter.commit_calls == 2);
    CHECK(adapter.state.variables == std::vector<i32>{-10, 5, -10, 42});
    CHECK(adapter.state.flags == 0x20u);
    CHECK(adapter.state.scenario_id == -4);
}

} // namespace
