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

bool ReadFlag(void* user, std::string_view key, bool& out) noexcept {
    const auto& fixture = *static_cast<Fixture*>(user);
    const auto it = fixture.flags.find(key);
    if (it == fixture.flags.end()) return false;
    out = it->second;
    return true;
}

bool ReadVariable(void* user, std::string_view key, i64& out) noexcept {
    const auto& fixture = *static_cast<Fixture*>(user);
    const auto it = fixture.variables.find(key);
    if (it == fixture.variables.end()) return false;
    out = it->second;
    return true;
}

bool ReadChapter(void* user, i64& out) noexcept {
    out = static_cast<Fixture*>(user)->chapter;
    return true;
}

bool CommitBatch(void* user, std::span<const DialogueWrite> writes) noexcept {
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

std::string_view ResolveText(void* user, std::string_view key, std::string_view locale) noexcept {
    for (const auto& entry : static_cast<Fixture*>(user)->texts) {
        if (std::string_view(entry.locale) == locale && std::string_view(entry.key) == key) return entry.text;
    }
    return {};
}

DialogueContext MakeContext(Fixture& fixture, std::string_view locale = "en") {
    DialogueContext context;
    context.user = &fixture;
    context.read_flag = ReadFlag;
    context.read_variable = ReadVariable;
    context.read_chapter = ReadChapter;
    context.commit_batch = CommitBatch;
    context.resolve_text = ResolveText;
    context.locale = locale;
    return context;
}

DialogueCondition FlagCondition(std::string key, bool value = true) {
    return DialogueFlagCondition{.key = std::move(key), .value = value};
}

DialogueCondition VariableCondition(std::string key, DialogueCompare compare, i64 value) {
    return DialogueVariableCondition{.key = std::move(key), .compare = compare, .value = value};
}

DialogueCondition ChapterCondition(DialogueCompare compare, i64 value) {
    return DialogueChapterCondition{.compare = compare, .value = value};
}

DialogueEffect FlagEffect(std::string key, DialogueFlagOp op) {
    return DialogueFlagEffect{.key = std::move(key), .op = op};
}

DialogueEffect VariableEffect(std::string key, DialogueVariableOp op, i64 value) {
    return DialogueVariableEffect{.key = std::move(key), .op = op, .value = value};
}

DialogueEffect ChapterEffect(i64 value) {
    return DialogueChapterEffect{.value = value};
}

DialogueNode Line(std::string id, std::string text_key, std::string target, std::string speaker = {}) {
    return {.id = std::move(id),
            .body = DialogueLine{
                .speaker_key = std::move(speaker), .text_key = std::move(text_key), .target = std::move(target)}};
}

DialogueNode end(std::string id, std::string ending_key) {
    return {.id = std::move(id), .body = DialogueEnd{.ending_key = std::move(ending_key)}};
}

DialogueChoice Choice(std::string id, std::string text_key, std::string target,
                      std::vector<DialogueCondition> conditions = {}, std::vector<DialogueEffect> effects = {}) {
    return {.id = std::move(id),
            .text_key = std::move(text_key),
            .conditions = std::move(conditions),
            .effects = std::move(effects),
            .target = std::move(target)};
}

DialogueNode Choose(std::string id, std::string prompt_key, std::vector<DialogueChoice> choices) {
    return {.id = std::move(id),
            .body = DialogueChoiceNode{.prompt_key = std::move(prompt_key), .choices = std::move(choices)}};
}

DialogueNode Branch(std::string id, std::vector<DialogueBranchEdge> edges) {
    return {.id = std::move(id), .body = DialogueBranch{.edges = std::move(edges)}};
}

DialogueBranchEdge Edge(std::string target, std::vector<DialogueCondition> conditions = {},
                        std::vector<DialogueEffect> effects = {}) {
    return {.conditions = std::move(conditions), .effects = std::move(effects), .target = std::move(target)};
}

bool HasIssue(const std::vector<DialogueDiagnostic>& diagnostics, DialogueIssue issue, std::string_view node = {},
              std::string_view choice = {}, std::string_view target = {}) {
    return std::ranges::any_of(diagnostics, [&](const DialogueDiagnostic& diagnostic) {
        if (diagnostic.issue != issue) return false;
        if (!node.empty() && diagnostic.node != node) return false;
        if (!choice.empty() && diagnostic.choice != choice) return false;
        if (!target.empty() && diagnostic.target != target) return false;
        return true;
    });
}

DialogueStory BasicLinkStory() {
    DialogueStory story;
    story.id = "links";
    story.initial = "line";
    story.nodes.push_back(Line("line", "line.key", "pick"));
    story.nodes.push_back(
        Choose("pick", "pick.key",
               {Choice("go", "choice.go", "done", {}, {VariableEffect("count", DialogueVariableOp::Add, 1)})}));
    story.nodes.push_back(end("done", "ending.key"));
    return story;
}

TEST_CASE("Dialogue validation reports malformed identifiers and references") {
    DialogueStory story;
    story.initial = "missing";
    story.nodes.push_back(Line("line", "", "nowhere"));
    story.nodes.push_back(Choose("dup", "", {}));
    story.nodes.push_back(
        Choose("pick", "pick.key",
               {Choice("", "", "absent"), Choice("same", "key.a", "dup", {FlagCondition("")}),
                Choice("same", "key.b", "dup", {}, {VariableEffect("", DialogueVariableOp::Set, 1)})}));
    story.nodes.push_back(Branch("dup", {Edge("gone", {VariableCondition("", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(Branch("empty.branch", {}));
    story.nodes.push_back(end("end", ""));
    story.nodes.push_back(end("", "ending.key"));

    const auto diagnostics = Validate(story);
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyStoryID));
    CHECK(HasIssue(diagnostics, DialogueIssue::DuplicateNodeID, "dup"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyNodeID));
    CHECK(HasIssue(diagnostics, DialogueIssue::MissingInitial, {}, {}, "missing"));
    CHECK(HasIssue(diagnostics, DialogueIssue::MissingTarget, "line", {}, "nowhere"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyTextKey, "line"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyTextKey, "dup"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyChoiceList, "dup"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyChoiceID, "pick"));
    CHECK(HasIssue(diagnostics, DialogueIssue::DuplicateChoiceID, "pick", "same"));
    CHECK(HasIssue(diagnostics, DialogueIssue::MissingTarget, "pick", "", "absent"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyKey, "pick", "same"));
    CHECK(HasIssue(diagnostics, DialogueIssue::MissingTarget, "dup", {}, "gone"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyBranch, "empty.branch"));
    CHECK(HasIssue(diagnostics, DialogueIssue::EmptyEndingKey, "end"));
    DialogueStory empty_initial;
    empty_initial.id = "empty.initial";
    CHECK(HasIssue(Validate(empty_initial), DialogueIssue::EmptyInitial));

    Fixture fixture;
    DialogueRunner runner(story, MakeContext(fixture));
    CHECK_FALSE(runner.Valid());
    CHECK_FALSE(runner.Diagnostics().empty());
    CHECK_FALSE(runner.Start());
    CHECK(runner.Frame().status == DialogueStatus::Blocked);
    CHECK(runner.Blocked() == DialogueBlock::MalformedStory);
    CHECK(runner.Frame().kind == DialogueNodeKind::None);
    CHECK(runner.Cursor().status == DialogueStatus::Blocked);
    CHECK_FALSE(runner.Resume({.story = "links", .node = "line", .status = DialogueStatus::Active}));

    const DialogueStory valid = BasicLinkStory();
    CHECK(Validate(valid).empty());
    DialogueRunner valid_runner(valid, MakeContext(fixture));
    CHECK(valid_runner.Valid());
    CHECK(valid_runner.Diagnostics().empty());
    CHECK(valid_runner.Start());
    CHECK(valid_runner.Frame().status == DialogueStatus::Active);
    CHECK(valid_runner.Frame().node_id == "line");
}

TEST_CASE("Dialogue choice guards distinguish available, unavailable and invalid") {
    DialogueStory story;
    story.id = "guards";
    story.initial = "pick";
    story.nodes.push_back(Choose(
        "pick", "pick.prompt",
        {Choice("ready", "choice.ready", "done", {FlagCondition("ready", true)}),
         Choice("locked", "choice.locked", "done", {FlagCondition("locked", true)}),
         Choice("score", "choice.score", "done", {VariableCondition("score", DialogueCompare::GreaterEqual, 10)}),
         Choice("broken.var", "choice.broken.var", "done", {VariableCondition("missing", DialogueCompare::Equal, 0)}),
         Choice("broken.flag", "choice.broken.flag", "done", {FlagCondition("missing")}),
         Choice("and.false", "choice.and.false", "done",
                {VariableCondition("score", DialogueCompare::GreaterEqual, 10),
                 VariableCondition("score", DialogueCompare::Less, 0)}),
         Choice("and.invalid", "choice.and.invalid", "done",
                {FlagCondition("ready", false), VariableCondition("missing", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(end("done", "ending.key"));

    Fixture fixture;
    fixture.flags["ready"] = true;
    fixture.flags["locked"] = false;
    fixture.variables["score"] = 12;
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());
    const auto& frame = runner.Frame();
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

    const auto saved = runner.Cursor();
    CHECK_FALSE(runner.Choose("absent"));
    CHECK(runner.Status() == DialogueStatus::Active);
    CHECK(runner.Cursor() == saved);
    CHECK_FALSE(runner.Choose("locked"));
    CHECK(runner.Status() == DialogueStatus::Active);
    CHECK(runner.Cursor() == saved);
    CHECK(runner.Choose("ready"));
    CHECK(fixture.commit_calls == 0);
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK(runner.Frame().ending_key == "ending.key");

    REQUIRE(runner.Start());
    fixture.flags["locked"] = true;
    fixture.variables["score"] = 1;
    REQUIRE(runner.Refresh());
    CHECK(runner.Frame().choices[1].state == DialogueChoiceState::Available);
    CHECK(runner.Frame().choices[2].state == DialogueChoiceState::Unavailable);
    CHECK_FALSE(runner.Choose("broken.var"));
    CHECK(runner.Status() == DialogueStatus::Blocked);
    CHECK(runner.Blocked() == DialogueBlock::InvalidCondition);
    CHECK(runner.Cursor().node == "pick");
    CHECK(fixture.commit_calls == 0);
}

TEST_CASE("Dialogue choice and branch effects stage over prior writes and commit once") {
    DialogueStory story;
    story.id = "chain";
    story.initial = "hub";
    story.nodes.push_back(
        Choose("hub", "hub.prompt",
               {Choice("take", "choice.take", "check",
                       {FlagCondition("allowed", true), VariableCondition("score", DialogueCompare::GreaterEqual, 10),
                        ChapterCondition(DialogueCompare::GreaterEqual, 2)},
                       {VariableEffect("score", DialogueVariableOp::Add, 5),
                        FlagEffect("brave", DialogueFlagOp::Toggle), ChapterEffect(3)})}));
    story.nodes.push_back(Branch("check", {Edge("second", {VariableCondition("score", DialogueCompare::Equal, 15)},
                                                {VariableEffect("score", DialogueVariableOp::Subtract, 4),
                                                 FlagEffect("seen", DialogueFlagOp::Set)}),
                                           Edge("done", {VariableCondition("missing", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(
        Branch("second", {Edge("say",
                               {VariableCondition("score", DialogueCompare::Equal, 11), FlagCondition("brave", true),
                                ChapterCondition(DialogueCompare::Equal, 3)},
                               {VariableEffect("other", DialogueVariableOp::Set, -7)})}));
    story.nodes.push_back(Line("say", "line.hello", "done", "npc"));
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
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());
    REQUIRE(runner.Choose("take"));
    CHECK(runner.Status() == DialogueStatus::Active);
    CHECK(runner.Frame().node_id == "say");
    CHECK(runner.Frame().text_key == "line.hello");
    CHECK(runner.Frame().text == "Hello there.");
    CHECK(runner.Frame().text_resolved);
    CHECK(runner.Frame().speaker_key == "npc");
    CHECK(runner.Frame().speaker == "npc");
    CHECK_FALSE(runner.Frame().speaker_resolved);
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

    CHECK_FALSE(runner.Choose("take"));
    CHECK(runner.Status() == DialogueStatus::Active);
    CHECK(runner.Frame().node_id == "say");
    CHECK(fixture.commit_calls == 1);
    CHECK(runner.Advance());
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK(runner.Frame().kind == DialogueNodeKind::End);
    CHECK(runner.Frame().ending_key == "ending.done");
    CHECK(runner.Frame().text == "Done.");
    CHECK(runner.Frame().text_resolved);
    CHECK_FALSE(runner.Advance());
    CHECK(runner.Status() == DialogueStatus::Ended);
}

TEST_CASE("Dialogue invalid effects and rejected commits leave world state untouched") {
    DialogueStory story;
    story.id = "atomic";
    story.initial = "fork";
    story.nodes.push_back(
        Choose("fork", "fork.prompt",
               {Choice("bad.ref", "choice.bad.ref", "done", {},
                       {VariableEffect("good", DialogueVariableOp::Set, 99),
                        VariableEffect("missing", DialogueVariableOp::Add, 1)}),
                Choice("overflow.add", "choice.overflow.add", "done", {},
                       {VariableEffect("good", DialogueVariableOp::Set, 99),
                        VariableEffect("max", DialogueVariableOp::Add, 1)}),
                Choice("overflow.min", "choice.overflow.min", "done", {},
                       {VariableEffect("min", DialogueVariableOp::Add, -1)}),
                Choice("overflow.sub", "choice.overflow.sub", "done", {},
                       {VariableEffect("zero", DialogueVariableOp::Subtract, std::numeric_limits<i64>::min())}),
                Choice("reject", "choice.reject", "done", {}, {FlagEffect("gate", DialogueFlagOp::Set)})}));
    story.nodes.push_back(Line("done", "done.key", "end"));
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
    DialogueRunner runner(story, MakeContext(fixture));
    for (const std::string_view name : {"bad.ref", "overflow.add", "overflow.min", "overflow.sub"}) {
        REQUIRE(runner.Start());
        CHECK_FALSE(runner.Choose(name));
        CHECK(runner.Status() == DialogueStatus::Blocked);
        CHECK(runner.Blocked() == DialogueBlock::InvalidEffect);
        CHECK(runner.Cursor().node == "fork");
        CHECK(fixture.commit_calls == 0);
        verify_unchanged(fixture);
    }

    fixture.reject_commit = true;
    REQUIRE(runner.Start());
    CHECK_FALSE(runner.Choose("reject"));
    CHECK(runner.Status() == DialogueStatus::Blocked);
    CHECK(runner.Blocked() == DialogueBlock::CommitFailed);
    CHECK(fixture.commit_calls == 1);
    verify_unchanged(fixture);

    DialogueContext missing_commit = MakeContext(fixture);
    missing_commit.commit_batch = nullptr;
    DialogueRunner without_commit(story, missing_commit);
    REQUIRE(without_commit.Start());
    CHECK_FALSE(without_commit.Choose("bad.ref"));
    CHECK(without_commit.Blocked() == DialogueBlock::InvalidEffect);
    CHECK(fixture.commit_calls == 1);
}

TEST_CASE("Dialogue bounds branch traversal and reports blocked exits") {
    DialogueStory loop;
    loop.id = "loop";
    loop.initial = "spin";
    loop.nodes.push_back(Branch("spin", {Edge("spin", {},
                                              {VariableEffect("counter", DialogueVariableOp::Add, 1),
                                               FlagEffect("seen", DialogueFlagOp::Toggle)})}));

    Fixture fixture;
    fixture.variables["counter"] = 5;
    fixture.flags["seen"] = false;
    DialogueContext context = MakeContext(fixture);
    context.max_branch_steps = 8;
    DialogueRunner runner(loop, context);
    REQUIRE(runner.Valid());
    CHECK_FALSE(runner.Start());
    CHECK(runner.Status() == DialogueStatus::Blocked);
    CHECK(runner.Blocked() == DialogueBlock::BranchStepLimit);
    CHECK(runner.Frame().node_id == "spin");
    CHECK(runner.Cursor() == (DialogueCursor{.story = "loop",
                                             .node = "spin",
                                             .status = DialogueStatus::Blocked,
                                             .blocked = DialogueBlock::BranchStepLimit}));
    CHECK(fixture.commit_calls == 0);
    CHECK(fixture.variables.at("counter") == 5);
    CHECK_FALSE(fixture.flags.at("seen"));

    DialogueStory empty;
    empty.id = "no.branch";
    empty.initial = "pick";
    empty.nodes.push_back(Branch("pick", {Edge("done", {FlagCondition("never", true)})}));
    empty.nodes.push_back(end("done", "ending"));
    Fixture blocked;
    blocked.flags["never"] = false;
    DialogueRunner blocked_runner(empty, MakeContext(blocked));
    CHECK_FALSE(blocked_runner.Start());
    CHECK(blocked_runner.Blocked() == DialogueBlock::NoBranch);
    CHECK(blocked_runner.Frame().node_id == "pick");
    CHECK(blocked.commit_calls == 0);

    DialogueStory chain;
    chain.id = "branch.chain";
    chain.initial = "first";
    chain.nodes.push_back(Branch("first", {Edge("second")}));
    chain.nodes.push_back(Branch("second", {Edge("done")}));
    chain.nodes.push_back(end("done", "ending"));
    Fixture chain_fixture;
    DialogueContext one_step = MakeContext(chain_fixture);
    one_step.max_branch_steps = 1;
    DialogueRunner limited(chain, one_step);
    CHECK_FALSE(limited.Start());
    CHECK(limited.Blocked() == DialogueBlock::BranchStepLimit);
    CHECK(limited.Frame().node_id == "second");
    DialogueContext two_steps = MakeContext(chain_fixture);
    two_steps.max_branch_steps = 2;
    DialogueRunner exact(chain, two_steps);
    CHECK(exact.Start());
    CHECK(exact.Status() == DialogueStatus::Ended);
    CHECK(exact.Frame().ending_key == "ending");
}

TEST_CASE("Dialogue cursor round-trips active, ended and blocked frames") {
    DialogueStory story;
    story.id = "cursor.story";
    story.initial = "intro";
    story.nodes.push_back(Line("intro", "line.intro", "pick"));
    story.nodes.push_back(
        Choose("pick", "pick.key",
               {Choice("go", "choice.go", "done", {}, {VariableEffect("count", DialogueVariableOp::Add, 1)}),
                Choice("broken", "choice.broken", "done", {VariableCondition("missing", DialogueCompare::Equal, 0)})}));
    story.nodes.push_back(end("done", "ending.key"));

    Fixture fixture;
    fixture.variables["count"] = 0;
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());
    const DialogueCursor active_line = runner.Cursor();
    CHECK(active_line == (DialogueCursor{.story = "cursor.story", .node = "intro", .status = DialogueStatus::Active}));

    DialogueRunner restored(story, MakeContext(fixture));
    REQUIRE(restored.Resume(active_line));
    CHECK(restored.Status() == DialogueStatus::Active);
    CHECK(restored.Frame().node_id == "intro");
    CHECK(restored.Frame().text_key == "line.intro");
    CHECK(fixture.commit_calls == 0);
    REQUIRE(restored.Advance());
    const DialogueCursor active_choice = restored.Cursor();
    CHECK(active_choice.node == "pick");
    CHECK(active_choice.status == DialogueStatus::Active);

    DialogueRunner second(story, MakeContext(fixture));
    REQUIRE(second.Resume(active_choice));
    CHECK(second.Frame().kind == DialogueNodeKind::Choice);
    CHECK(second.Frame().choices.size() == 2);
    REQUIRE(second.Choose("go"));
    CHECK(second.Status() == DialogueStatus::Ended);
    CHECK(fixture.commit_calls == 1);
    CHECK(fixture.variables.at("count") == 1);
    const DialogueCursor ended = second.Cursor();
    CHECK(ended == (DialogueCursor{.story = "cursor.story", .node = "done", .status = DialogueStatus::Ended}));

    DialogueRunner third(story, MakeContext(fixture));
    REQUIRE(third.Resume(ended));
    CHECK(third.Status() == DialogueStatus::Ended);
    CHECK(third.Frame().ending_key == "ending.key");
    CHECK(third.Frame().text_key == "ending.key");
    CHECK(fixture.commit_calls == 1);

    DialogueRunner blocked_runner(story, MakeContext(fixture));
    REQUIRE(blocked_runner.Start());
    REQUIRE(blocked_runner.Advance());
    CHECK_FALSE(blocked_runner.Choose("broken"));
    CHECK(blocked_runner.Status() == DialogueStatus::Blocked);
    CHECK(blocked_runner.Blocked() == DialogueBlock::InvalidCondition);
    const DialogueCursor blocked = blocked_runner.Cursor();
    CHECK(blocked.node == "pick");
    CHECK(blocked.blocked == DialogueBlock::InvalidCondition);

    DialogueRunner blocked_restored(story, MakeContext(fixture));
    REQUIRE(blocked_restored.Resume(blocked));
    CHECK(blocked_restored.Status() == DialogueStatus::Blocked);
    CHECK(blocked_restored.Blocked() == DialogueBlock::InvalidCondition);
    CHECK(blocked_restored.Frame().node_id == "pick");
    CHECK_FALSE(blocked_restored.Advance());
    CHECK_FALSE(blocked_restored.Choose("go"));
    CHECK(blocked_restored.Cursor() == blocked);

    DialogueRunner steady(story, MakeContext(fixture));
    REQUIRE(steady.Start());
    const DialogueCursor saved = steady.Cursor();
    CHECK_FALSE(steady.Resume({.story = "other", .node = "intro", .status = DialogueStatus::Active}));
    CHECK_FALSE(steady.Resume({.story = "cursor.story", .node = "absent", .status = DialogueStatus::Active}));
    CHECK_FALSE(steady.Resume({.story = "cursor.story", .node = "intro", .status = DialogueStatus::Ended}));
    CHECK_FALSE(steady.Resume(
        {.story = "cursor.story", .node = "intro", .status = DialogueStatus::Blocked, .blocked = DialogueBlock::None}));
    CHECK_FALSE(steady.Resume({.story = "cursor.story", .node = "", .status = DialogueStatus::Active}));
    CHECK_FALSE(steady.Resume({}));
    CHECK(steady.Status() == DialogueStatus::Active);
    CHECK(steady.Cursor() == saved);
    CHECK(steady.Refresh());
    CHECK(steady.Frame().node_id == "intro");
}

TEST_CASE("Dialogue resolves heterogeneous localizations with stable key fallback") {
    DialogueStory story;
    story.id = "loc";
    story.initial = "greet";
    story.nodes.push_back(Line("greet", "greet.hello", "pick", "actor.ryu"));
    story.nodes.push_back(
        Choose("pick", "pick.prompt", {Choice("yes", "choice.yes", "done"), Choice("maybe", "choice.maybe", "done")}));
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
        DialogueRunner runner(story, MakeContext(fixture, "en"));
        REQUIRE(runner.Start());
        CHECK(runner.Frame().text == "Hello");
        CHECK(runner.Frame().text_resolved);
        CHECK(runner.Frame().speaker == "Ryu");
        CHECK(runner.Frame().speaker_resolved);
        REQUIRE(runner.Advance());
        CHECK(runner.Frame().text == "Yes or no?");
        REQUIRE(runner.Frame().choices.size() == 2);
        CHECK(runner.Frame().choices[0].text == "Yes");
        CHECK(runner.Frame().choices[0].resolved);
        CHECK(runner.Frame().choices[1].text == "Maybe");
        CHECK(runner.Frame().choices[1].resolved);
        REQUIRE(runner.Choose("yes"));
        CHECK(runner.Frame().text == "Peace at last.");
        CHECK(runner.Frame().text_resolved);
    }
    {
        DialogueRunner runner(story, MakeContext(fixture, "ja"));
        REQUIRE(runner.Start());
        CHECK(runner.Frame().text == long_japanese);
        CHECK(runner.Frame().text.size() > 255);
        CHECK(runner.Frame().text_resolved);
        CHECK(runner.Frame().speaker == "リュウ");
        REQUIRE(runner.Advance());
        CHECK(runner.Frame().text == "選んでください");
        CHECK(runner.Frame().choices[0].text == "choice.yes");
        CHECK_FALSE(runner.Frame().choices[0].resolved);
        CHECK(runner.Frame().choices[0].text_key == "choice.yes");
        CHECK(runner.Frame().choices[1].text == "choice.maybe");
        CHECK_FALSE(runner.Frame().choices[1].resolved);
        REQUIRE(runner.Choose("yes"));
        CHECK(runner.Frame().ending_key == "ending.peace");
        CHECK(runner.Frame().text_key == "ending.peace");
        CHECK(runner.Frame().text == "ending.peace");
        CHECK_FALSE(runner.Frame().text_resolved);
    }
    {
        DialogueRunner runner(story, MakeContext(fixture, "xx"));
        REQUIRE(runner.Start());
        CHECK(runner.Frame().text == "greet.hello");
        CHECK_FALSE(runner.Frame().text_resolved);
        CHECK(runner.Frame().speaker == "actor.ryu");
        CHECK_FALSE(runner.Frame().speaker_resolved);
        CHECK(runner.Frame().text_key == "greet.hello");
        CHECK(runner.Frame().speaker_key == "actor.ryu");
    }
    {
        DialogueContext no_text = MakeContext(fixture, "en");
        no_text.resolve_text = nullptr;
        DialogueRunner runner(story, no_text);
        REQUIRE(runner.Start());
        CHECK(runner.Frame().text == "greet.hello");
        CHECK_FALSE(runner.Frame().text_resolved);
        CHECK(runner.Frame().speaker == "actor.ryu");
    }
}

TEST_CASE("Dialogue keeps signed comparisons and all condition kinds exact") {
    DialogueStory story;
    story.id = "conditions";
    story.initial = "pick";
    story.nodes.push_back(Choose(
        "pick", "pick.prompt",
        {Choice("eq", "c.eq", "done", {VariableCondition("neg", DialogueCompare::Equal, -5)}),
         Choice("ne", "c.ne", "done", {VariableCondition("neg", DialogueCompare::NotEqual, -5)}),
         Choice("lt", "c.lt", "done", {VariableCondition("neg", DialogueCompare::Less, -4)}),
         Choice("le", "c.le", "done", {VariableCondition("neg", DialogueCompare::LessEqual, -5)}),
         Choice("gt", "c.gt", "done", {VariableCondition("neg", DialogueCompare::Greater, -6)}),
         Choice("ge", "c.ge", "done", {VariableCondition("neg", DialogueCompare::GreaterEqual, -5)}),
         Choice("flag.false", "c.flag.false", "done", {FlagCondition("on")}),
         Choice("flag.off", "c.flag.off", "done", {FlagCondition("off", false)}),
         Choice("chapter.eq", "c.chapter.eq", "done", {ChapterCondition(DialogueCompare::Equal, -2)}),
         Choice("chapter.lt", "c.chapter.lt", "done", {ChapterCondition(DialogueCompare::Less, -2)}),
         Choice("chapter.ge", "c.chapter.ge", "done", {ChapterCondition(DialogueCompare::GreaterEqual, -2)}),
         Choice("flag.missing", "c.flag.missing", "done", {FlagCondition("missing")}),
         Choice("var.missing", "c.var.missing", "done", {VariableCondition("missing", DialogueCompare::Equal, 0)}),
         Choice("min", "c.min", "done",
                {VariableCondition("min", DialogueCompare::LessEqual, std::numeric_limits<i64>::min())}),
         Choice("max", "c.max", "done",
                {VariableCondition("max", DialogueCompare::GreaterEqual, std::numeric_limits<i64>::max())})}));
    story.nodes.push_back(end("done", "ending"));

    Fixture fixture;
    fixture.variables["neg"] = -5;
    fixture.variables["min"] = std::numeric_limits<i64>::min();
    fixture.variables["max"] = std::numeric_limits<i64>::max();
    fixture.flags["on"] = true;
    fixture.flags["off"] = false;
    fixture.chapter = -2;
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());
    const auto& choices = runner.Frame().choices;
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

    DialogueContext no_chapter = MakeContext(fixture);
    no_chapter.read_chapter = nullptr;
    DialogueRunner missing_chapter(story, no_chapter);
    REQUIRE(missing_chapter.Start());
    for (const auto& view : missing_chapter.Frame().choices) {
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
        choices.push_back(Choice("choice." + suffix, "text." + suffix, "end." + suffix, {},
                                 {VariableEffect("picked", DialogueVariableOp::Set, static_cast<i64>(i))}));
    }
    wide.nodes.push_back(Choose("root", "prompt.wide", std::move(choices)));
    CHECK(Validate(wide).empty());

    Fixture fixture;
    fixture.variables["picked"] = 0;
    fixture.texts.push_back({"en", long_key, "A very long ending translation " + long_key});
    DialogueRunner runner(wide, MakeContext(fixture));
    REQUIRE(runner.Start());
    REQUIRE(runner.Frame().choices.size() == 300);
    CHECK(runner.Frame().choices.front().id == "choice.0");
    CHECK(runner.Frame().choices.back().id == "choice.299");
    CHECK(runner.Frame().choices.back().text_key == "text.299");
    REQUIRE(runner.Choose("choice.299"));
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK(runner.Frame().node_id == "end.299");
    CHECK(runner.Frame().ending_key == long_key);
    CHECK(runner.Frame().text_key == long_key);
    CHECK(runner.Frame().text == "A very long ending translation " + long_key);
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
        chain.nodes.push_back(Line("l" + std::to_string(i), "text." + std::to_string(i), next));
    }
    chain.nodes.push_back(end("end", "finished"));
    CHECK(Validate(chain).empty());
    Fixture chain_fixture;
    DialogueRunner chain_runner(chain, MakeContext(chain_fixture));
    REQUIRE(chain_runner.Start());
    for (usize i = 0; i < 260; ++i) {
        CHECK(chain_runner.Frame().node_id == "l" + std::to_string(i));
        CHECK(chain_runner.Frame().text_key == "text." + std::to_string(i));
        REQUIRE(chain_runner.Advance());
    }
    CHECK(chain_runner.Status() == DialogueStatus::Ended);
    CHECK(chain_runner.Frame().ending_key == "finished");
    CHECK(chain_fixture.commit_calls == 0);
}

bool ParseSlot(std::string_view key, std::string_view prefix, usize& out) noexcept {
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

bool ScenarioReadFlag(void* user, std::string_view key, bool& out) noexcept {
    const auto& adapter = *static_cast<ScenarioAdapter*>(user);
    usize bit = 0;
    if (!ParseSlot(key, "flag.", bit) || bit >= 32) return false;
    out = ((adapter.state.flags >> static_cast<unsigned>(bit)) & 1u) != 0u;
    return true;
}

bool ScenarioReadVariable(void* user, std::string_view key, i64& out) noexcept {
    const auto& adapter = *static_cast<ScenarioAdapter*>(user);
    usize slot = 0;
    if (!ParseSlot(key, "var.", slot) || slot >= adapter.state.variables.size()) return false;
    out = adapter.state.variables[slot];
    return true;
}

bool ScenarioReadChapter(void* user, i64& out) noexcept {
    out = static_cast<ScenarioAdapter*>(user)->state.scenario_id;
    return true;
}

bool ScenarioCommit(void* user, std::span<const DialogueWrite> writes) noexcept {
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
            if (!ParseSlot(write.key, "flag.", bit) || bit >= 32) return false;
            const auto mask = static_cast<u32>(1u) << static_cast<unsigned>(bit);
            flags = write.flag ? (flags | mask) : (flags & ~mask);
            break;
        }
        case DialogueValueKind::Variable: {
            usize slot = 0;
            if (!ParseSlot(write.key, "var.", slot) || slot >= variables.size()) return false;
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
    story.nodes.push_back(Choose(
        "pick", "pick.key",
        {Choice("ok", "choice.ok", "done",
                {FlagCondition("flag.5", true), VariableCondition("var.2", DialogueCompare::Less, 0),
                 ChapterCondition(DialogueCompare::LessEqual, -4)},
                {VariableEffect("var.2", DialogueVariableOp::Add, -3), FlagEffect("flag.5", DialogueFlagOp::Toggle),
                 FlagEffect("flag.0", DialogueFlagOp::Set), ChapterEffect(-1)}),
         Choice("bad.slot", "choice.bad.slot", "done", {},
                {VariableEffect("var.0", DialogueVariableOp::Set, 77),
                 VariableEffect("var.99", DialogueVariableOp::Set, 1)})}));
    story.nodes.push_back(Line("done", "line.done", "end"));
    story.nodes.push_back(end("end", "ending"));

    ScenarioAdapter adapter;
    adapter.state.scenario_id = -4;
    adapter.state.flags = 0x22u;
    adapter.state.variables = {-10, 5, -7, 42};
    DialogueContext context;
    context.user = &adapter;
    context.read_flag = ScenarioReadFlag;
    context.read_variable = ScenarioReadVariable;
    context.read_chapter = ScenarioReadChapter;
    context.commit_batch = ScenarioCommit;
    DialogueRunner runner(story, context);
    REQUIRE(runner.Start());
    REQUIRE(runner.Frame().choices.size() == 2);
    CHECK(runner.Frame().choices[0].state == DialogueChoiceState::Available);

    CHECK_FALSE(runner.Choose("bad.slot"));
    CHECK(runner.Status() == DialogueStatus::Blocked);
    CHECK(runner.Blocked() == DialogueBlock::InvalidEffect);
    CHECK(adapter.commit_calls == 0);
    CHECK(adapter.state.variables == std::vector<i32>{-10, 5, -7, 42});

    REQUIRE(runner.Start());
    REQUIRE(runner.Choose("ok"));
    CHECK(runner.Status() == DialogueStatus::Active);
    CHECK(runner.Frame().node_id == "done");
    CHECK(adapter.commit_calls == 1);
    CHECK(adapter.state.variables == std::vector<i32>{-10, 5, -10, 42});
    CHECK(adapter.state.flags == 0x3u);
    CHECK(adapter.state.scenario_id == -1);
    REQUIRE(runner.Advance());
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK(adapter.commit_calls == 1);

    adapter.reject = true;
    adapter.state.flags = 0x20u;
    adapter.state.scenario_id = -4;
    REQUIRE(runner.Start());
    CHECK_FALSE(runner.Choose("ok"));
    CHECK(runner.Blocked() == DialogueBlock::CommitFailed);
    CHECK(adapter.commit_calls == 2);
    CHECK(adapter.state.variables == std::vector<i32>{-10, 5, -10, 42});
    CHECK(adapter.state.flags == 0x20u);
    CHECK(adapter.state.scenario_id == -4);
}

} // namespace
