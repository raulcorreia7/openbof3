#include <bof3/dialogue.hpp>
#include <bof3/domain/ui/dialogue_menu_controller.hpp>

#include <doctest/doctest.h>
#include <limits>
#include <map>
#include <span>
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
    std::map<std::string, bool, std::less<>> flags;
    std::map<std::string, i64, std::less<>> variables;
    std::vector<TextEntry> texts;
    i64 chapter{};
    u32 commits{};
    bool reject{};

    void AddText(std::string key, std::string text, std::string locale = "en") {
        texts.push_back({std::move(locale), std::move(key), std::move(text)});
    }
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
    ++fixture.commits;
    if (fixture.reject) return false;
    for (const auto& write : writes) {
        if (write.kind == DialogueValueKind::Chapter) continue;
        if (write.key.empty()) return false;
        if (write.kind != DialogueValueKind::Flag && write.kind != DialogueValueKind::Variable) return false;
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
        }
    }
    return true;
}

std::string_view ResolveText(void* user, std::string_view key, std::string_view locale) noexcept {
    for (const auto& entry : static_cast<Fixture*>(user)->texts) {
        if (entry.locale == locale && entry.key == key) return entry.text;
    }
    return {};
}

DialogueContext MakeContext(Fixture& fixture) {
    DialogueContext context;
    context.user = &fixture;
    context.read_flag = ReadFlag;
    context.read_variable = ReadVariable;
    context.read_chapter = ReadChapter;
    context.commit_batch = CommitBatch;
    context.resolve_text = ResolveText;
    context.locale = "en";
    return context;
}

DialogueCondition FlagCondition(std::string key, bool value = true) {
    return DialogueFlagCondition{.key = std::move(key), .value = value};
}

DialogueCondition VariableCondition(std::string key, DialogueCompare compare, i64 value) {
    return DialogueVariableCondition{.key = std::move(key), .compare = compare, .value = value};
}

DialogueEffect FlagEffect(std::string key, DialogueFlagOp op) {
    return DialogueFlagEffect{.key = std::move(key), .op = op};
}

DialogueNode LineNode(std::string id, std::string text_key, std::string target) {
    return {.id = std::move(id),
            .body = DialogueLine{.speaker_key = {}, .text_key = std::move(text_key), .target = std::move(target)}};
}

DialogueChoice MakeChoice(std::string id, std::string target, std::vector<DialogueCondition> conditions = {},
                          std::vector<DialogueEffect> effects = {}) {
    std::string text_key = id + ".text";
    return {.id = std::move(id),
            .text_key = std::move(text_key),
            .conditions = std::move(conditions),
            .effects = std::move(effects),
            .target = std::move(target)};
}

DialogueNode ChoiceNode(std::string id, std::string prompt_key, std::vector<DialogueChoice> choices) {
    return {.id = std::move(id),
            .body = DialogueChoiceNode{.prompt_key = std::move(prompt_key), .choices = std::move(choices)}};
}

DialogueNode EndNode(std::string id, std::string ending_key) {
    return {.id = std::move(id), .body = DialogueEnd{.ending_key = std::move(ending_key)}};
}

TEST_CASE("DialogueMenu pages localized line text and advances only after the last page") {
    DialogueStory story;
    story.id = "paging";
    story.initial = "opening";
    story.nodes.push_back(LineNode("opening", "opening.text", "follow"));
    story.nodes.push_back(LineNode("follow", "follow.text", "done"));
    story.nodes.push_back(EndNode("done", "done.text"));

    Fixture fixture;
    fixture.AddText("opening.text", "一\n二\n三\n四\n\f五\n六");
    fixture.AddText("done.text", "end");
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());

    DialogueMenu menu;
    menu.lines_per_page = 2;
    REQUIRE(menu.Resume(runner.Frame()));

    const auto first = menu.Page(runner.Frame());
    CHECK(first.page == 0u);
    CHECK(first.pages == 3u);
    CHECK(first.text == "一\n二");
    CHECK(first.first);
    CHECK_FALSE(first.last);

    auto result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(result.moved);
    CHECK(menu.Page(runner.Frame()).text == "三\n四");

    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(menu.Page(runner.Frame()).text == "五\n六");
    CHECK(menu.Page(runner.Frame()).last);

    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Advance);
    CHECK(result.choice_id.empty());
    REQUIRE(runner.Advance());

    result = menu.Advance(runner.Frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Text);
    const auto fallback = menu.Page(runner.Frame());
    CHECK(fallback.page == 0u);
    CHECK(fallback.pages == 1u);
    CHECK(fallback.text == "follow.text");
    CHECK(fallback.last);

    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Advance);
    REQUIRE(runner.Advance());
    CHECK(runner.Status() == DialogueStatus::Ended);

    result = menu.Advance(runner.Frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Ended);
    CHECK(menu.Page(runner.Frame()).text == "end");
    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Close);
}

TEST_CASE("DialogueMenu pages choice prompts before exposing only available selections") {
    DialogueStory story;
    story.id = "choices";
    story.initial = "ask";
    story.nodes.push_back(
        ChoiceNode("ask", "ask.prompt",
                   {MakeChoice("locked", "done", {FlagCondition("locked_open")}),
                    MakeChoice("broken", "done", {VariableCondition("missing.var", DialogueCompare::Equal, 1)}),
                    MakeChoice("accept", "done", {}, {FlagEffect("accepted", DialogueFlagOp::Set)}),
                    MakeChoice("leave", "done")}));
    story.nodes.push_back(EndNode("done", "done.text"));

    Fixture fixture;
    fixture.flags["locked_open"] = false;
    fixture.flags["accepted"] = false;
    fixture.AddText("ask.prompt", "a\nb\nc\nd\ne");
    fixture.AddText("done.text", "done");
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());

    DialogueMenu menu;
    menu.lines_per_page = 2;
    menu.choices_per_page = 2;
    REQUIRE(menu.Resume(runner.Frame()));

    auto view = menu.Choices(runner.Frame());
    CHECK_FALSE(view.open);
    CHECK(view.has_available);
    CHECK(view.selected == 2u);
    CHECK(view.first == 2u);
    CHECK(view.page == 1u);
    CHECK(view.pages == 2u);
    REQUIRE(view.items.size() == 2u);
    CHECK(view.items[0].id == "accept");
    CHECK(view.items[1].id == "leave");
    CHECK(menu.SelectedChoice(runner.Frame()) == "accept");

    auto result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(result.moved);
    CHECK_FALSE(menu.Choices(runner.Frame()).open);
    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(menu.Choices(runner.Frame()).open);

    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "accept");
    REQUIRE(runner.Choose(result.choice_id));
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK(fixture.flags["accepted"]);
    CHECK(fixture.commits == 1u);
}

TEST_CASE("DialogueMenu navigates available choices by stable id and refreshes around it") {
    DialogueStory story;
    story.id = "refresh";
    story.initial = "pick";
    story.nodes.push_back(
        ChoiceNode("pick", "pick.prompt",
                   {MakeChoice("alpha", "done"), MakeChoice("beta", "done", {FlagCondition("beta_open")}),
                    MakeChoice("gamma", "done", {FlagCondition("gamma_open")}), MakeChoice("delta", "done")}));
    story.nodes.push_back(EndNode("done", "done.text"));

    Fixture fixture;
    fixture.flags["beta_open"] = false;
    fixture.flags["gamma_open"] = true;
    fixture.AddText("pick.prompt", "pick");
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());

    DialogueMenu menu;
    menu.choices_per_page = 2;
    REQUIRE(menu.Resume(runner.Frame()));
    CHECK(menu.SelectedChoice(runner.Frame()) == "alpha");

    auto result = menu.Advance(runner.Frame(), {.down = true});
    CHECK(result.action == DialogueMenu::Action::Wait);
    CHECK(result.moved);
    CHECK(menu.SelectedChoice(runner.Frame()) == "gamma");
    CHECK(menu.Choices(runner.Frame()).selected == 2u);
    CHECK(menu.Choices(runner.Frame()).page == 1u);

    result = menu.Advance(runner.Frame(), {.up = true});
    CHECK(result.moved);
    CHECK(menu.SelectedChoice(runner.Frame()) == "alpha");
    CHECK(menu.Choices(runner.Frame()).page == 0u);

    result = menu.Advance(runner.Frame(), {.up = true});
    CHECK(result.moved);
    CHECK(menu.SelectedChoice(runner.Frame()) == "delta");
    CHECK(menu.Choices(runner.Frame()).selected == 3u);

    result = menu.Advance(runner.Frame(), {.down = true});
    CHECK(result.moved);
    CHECK(menu.SelectedChoice(runner.Frame()) == "alpha");
    result = menu.Advance(runner.Frame(), {.down = true});
    CHECK(menu.SelectedChoice(runner.Frame()) == "gamma");

    fixture.flags["beta_open"] = true;
    REQUIRE(runner.Refresh());
    result = menu.Advance(runner.Frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Choices);
    CHECK(menu.SelectedChoice(runner.Frame()) == "gamma");

    fixture.flags["gamma_open"] = false;
    REQUIRE(runner.Refresh());
    result = menu.Advance(runner.Frame(), {});
    CHECK(menu.SelectedChoice(runner.Frame()) == "delta");
    CHECK(menu.Choices(runner.Frame()).selected == 3u);

    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "delta");
    REQUIRE(runner.Choose(result.choice_id));
    CHECK(runner.Status() == DialogueStatus::Ended);
}

TEST_CASE("DialogueMenu cancel takes priority and leaves runner state untouched") {
    DialogueStory story;
    story.id = "cancel";
    story.initial = "opening";
    story.nodes.push_back(LineNode("opening", "opening.text", "pick"));
    story.nodes.push_back(ChoiceNode(
        "pick", "pick.prompt",
        {MakeChoice("go", "done", {}, {FlagEffect("chosen", DialogueFlagOp::Set)}), MakeChoice("stay", "done")}));
    story.nodes.push_back(EndNode("done", "done.text"));

    Fixture fixture;
    fixture.flags["chosen"] = false;
    fixture.AddText("opening.text", "one\ntwo\nthree");
    fixture.AddText("pick.prompt", "pick");
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());

    DialogueMenu menu;
    menu.lines_per_page = 2;
    REQUIRE(menu.Resume(runner.Frame()));

    auto result = menu.Advance(runner.Frame(), {.confirm = true, .cancel = true});
    CHECK(result.action == DialogueMenu::Action::Cancel);
    CHECK_FALSE(result.moved);
    CHECK(runner.Status() == DialogueStatus::Active);
    CHECK(runner.Cursor().node == "opening");
    CHECK(menu.Page(runner.Frame()).page == 0u);

    REQUIRE(menu.Resume(runner.Frame()));
    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Advance);
    REQUIRE(runner.Advance());

    result = menu.Advance(runner.Frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Choices);
    const DialogueCursor before = runner.Cursor();
    result = menu.Advance(runner.Frame(), {.confirm = true, .cancel = true});
    CHECK(result.action == DialogueMenu::Action::Cancel);
    CHECK(result.choice_id.empty());
    CHECK(runner.Cursor() == before);
    CHECK_FALSE(fixture.flags.at("chosen"));

    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "go");
    REQUIRE(runner.Choose(result.choice_id));
    CHECK(fixture.flags["chosen"]);
    CHECK(runner.Status() == DialogueStatus::Ended);
}

TEST_CASE("DialogueMenu closes blocked and ended frames and rejects non-presentable frames") {
    DialogueFrame empty;
    DialogueMenu menu;
    CHECK_FALSE(menu.Resume(empty));
    CHECK(DialogueMenu::CurrentMode(empty) == DialogueMenu::Mode::Closed);
    auto result = menu.Advance(empty, {.confirm = true, .cancel = true});
    CHECK(result.action == DialogueMenu::Action::Wait);
    CHECK(menu.Page(empty).pages == 1u);
    CHECK_FALSE(menu.Choices(empty).open);

    DialogueFrame branch;
    branch.status = DialogueStatus::Active;
    branch.kind = DialogueNodeKind::Branch;
    CHECK_FALSE(menu.Resume(branch));
    result = menu.Advance(branch, {.cancel = true});
    CHECK(result.action == DialogueMenu::Action::Wait);

    DialogueStory broken;
    broken.id = "broken";
    broken.initial = "bad";
    broken.nodes.push_back(LineNode("bad", "bad.text", "missing"));
    Fixture blocked_fixture;
    DialogueRunner blocked_runner(broken, MakeContext(blocked_fixture));
    CHECK_FALSE(blocked_runner.Start());
    CHECK(blocked_runner.Status() == DialogueStatus::Blocked);
    CHECK(menu.Resume(blocked_runner.Frame()));
    CHECK(DialogueMenu::CurrentMode(blocked_runner.Frame()) == DialogueMenu::Mode::Blocked);
    result = menu.Advance(blocked_runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Close);
    CHECK(blocked_runner.Status() == DialogueStatus::Blocked);

    DialogueStory ending;
    ending.id = "ending";
    ending.initial = "line";
    ending.nodes.push_back(LineNode("line", "line.text", "done"));
    ending.nodes.push_back(EndNode("done", "done.text"));
    Fixture ending_fixture;
    ending_fixture.AddText("line.text", "line");
    ending_fixture.AddText("done.text", "first\nsecond");
    DialogueRunner ending_runner(ending, MakeContext(ending_fixture));
    REQUIRE(ending_runner.Start());
    REQUIRE(ending_runner.Advance());
    CHECK(ending_runner.Status() == DialogueStatus::Ended);

    menu.lines_per_page = 1;
    REQUIRE(menu.Resume(ending_runner.Frame()));
    CHECK(menu.Page(ending_runner.Frame()).pages == 2u);
    result = menu.Advance(ending_runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    result = menu.Advance(ending_runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Close);
    REQUIRE(menu.Resume(ending_runner.Frame()));
    result = menu.Advance(ending_runner.Frame(), {.cancel = true});
    CHECK(result.action == DialogueMenu::Action::Close);
}

TEST_CASE("DialogueMenu resumes from the runner frame without owning story state") {
    DialogueStory story;
    story.id = "resume";
    story.initial = "intro";
    story.nodes.push_back(LineNode("intro", "intro.text", "pick"));
    story.nodes.push_back(ChoiceNode(
        "pick", "pick.prompt",
        {MakeChoice("alpha", "done", {}, {FlagEffect("alpha", DialogueFlagOp::Set)}), MakeChoice("beta", "done")}));
    story.nodes.push_back(EndNode("done", "done.text"));

    Fixture first;
    first.AddText("intro.text", "first\nsecond");
    first.AddText("pick.prompt", "pick");
    DialogueRunner runner(story, MakeContext(first));
    REQUIRE(runner.Start());
    DialogueMenu menu;
    menu.lines_per_page = 1;
    REQUIRE(menu.Resume(runner.Frame()));
    CHECK(menu.Advance(runner.Frame(), {.confirm = true}).action == DialogueMenu::Action::Page);
    CHECK(menu.Page(runner.Frame()).page == 1u);
    const DialogueCursor line_cursor = runner.Cursor();

    Fixture second;
    second.AddText("intro.text", "first\nsecond");
    second.AddText("pick.prompt", "pick");
    DialogueRunner restored(story, MakeContext(second));
    REQUIRE(restored.Resume(line_cursor));
    DialogueMenu restored_menu;
    restored_menu.lines_per_page = 1;
    REQUIRE(restored_menu.Resume(restored.Frame()));
    CHECK(restored_menu.Page(restored.Frame()).page == 0u);
    CHECK(restored_menu.Page(restored.Frame()).text == "first");
    CHECK(restored_menu.Advance(restored.Frame(), {.confirm = true}).action == DialogueMenu::Action::Page);
    CHECK(restored_menu.Advance(restored.Frame(), {.confirm = true}).action == DialogueMenu::Action::Advance);
    REQUIRE(restored.Advance());
    const DialogueCursor pick_cursor = restored.Cursor();
    CHECK(pick_cursor.node == "pick");

    Fixture third;
    third.flags["alpha"] = false;
    third.AddText("pick.prompt", "pick");
    DialogueRunner picked(story, MakeContext(third));
    REQUIRE(picked.Resume(pick_cursor));
    DialogueMenu picked_menu;
    REQUIRE(picked_menu.Resume(picked.Frame()));
    CHECK(picked_menu.Choices(picked.Frame()).open);
    CHECK(picked_menu.SelectedChoice(picked.Frame()) == "alpha");
    const auto result = picked_menu.Advance(picked.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "alpha");
    REQUIRE(picked.Choose(result.choice_id));
    CHECK(third.flags["alpha"]);
    CHECK(picked.Status() == DialogueStatus::Ended);
}

TEST_CASE("DialogueMenu honors unlimited paging and refuses all-unavailable choices") {
    DialogueStory story;
    story.id = "empty";
    story.initial = "ask";
    story.nodes.push_back(
        ChoiceNode("ask", "ask.prompt",
                   {MakeChoice("one", "done", {FlagCondition("off")}),
                    MakeChoice("two", "done", {VariableCondition("missing.var", DialogueCompare::Equal, 0)}),
                    MakeChoice("three", "done", {FlagCondition("off2")})}));
    story.nodes.push_back(EndNode("done", "done.text"));

    Fixture fixture;
    fixture.flags["off"] = false;
    fixture.flags["off2"] = false;
    fixture.AddText("ask.prompt", "a\nb\fc");
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());

    DialogueMenu menu;
    menu.lines_per_page = 0;
    menu.choices_per_page = 0;
    REQUIRE(menu.Resume(runner.Frame()));
    CHECK(menu.Page(runner.Frame()).pages == 2u);
    CHECK(menu.Page(runner.Frame()).text == "a\nb");
    auto result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(menu.Page(runner.Frame()).text == "c");

    auto view = menu.Choices(runner.Frame());
    CHECK(view.open);
    CHECK_FALSE(view.has_available);
    CHECK(view.selected == 3u);
    CHECK(view.items.size() == 3u);
    CHECK(view.pages == 1u);

    result = menu.Advance(runner.Frame(), {.up = true});
    CHECK_FALSE(result.moved);
    result = menu.Advance(runner.Frame(), {.down = true});
    CHECK_FALSE(result.moved);
    result = menu.Advance(runner.Frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Wait);
    CHECK(result.choice_id.empty());
    CHECK(runner.Status() == DialogueStatus::Active);
    result = menu.Advance(runner.Frame(), {.cancel = true});
    CHECK(result.action == DialogueMenu::Action::Cancel);
}

TEST_CASE("DialogueMenu paginates choices safely at maximum page sizes") {
    DialogueStory story;
    story.id = "max.pages";
    story.initial = "pick";
    story.nodes.push_back(ChoiceNode("pick", "pick.prompt", {MakeChoice("alpha", "done"), MakeChoice("beta", "done")}));
    story.nodes.push_back(EndNode("done", "done.text"));
    Fixture fixture;
    DialogueRunner runner(story, MakeContext(fixture));
    REQUIRE(runner.Start());

    DialogueMenu menu;
    menu.choices_per_page = std::numeric_limits<usize>::max();
    REQUIRE(menu.Resume(runner.Frame()));
    auto view = menu.Choices(runner.Frame());
    CHECK(view.pages == 1u);
    CHECK(view.page == 0u);
    CHECK(view.first == 0u);
    CHECK_EQ(view.items.size(), 2u);
    CHECK(menu.SelectedChoice(runner.Frame()) == "alpha");
    const auto step = menu.Advance(runner.Frame(), {.down = true});
    CHECK(step.moved);
    CHECK(menu.SelectedChoice(runner.Frame()) == "beta");
    view = menu.Choices(runner.Frame());
    CHECK(view.pages == 1u);
    CHECK(view.selected == 1u);
    CHECK_EQ(view.items.size(), 2u);
}

} // namespace
