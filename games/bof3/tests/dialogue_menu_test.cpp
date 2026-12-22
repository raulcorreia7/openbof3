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

    void add_text(std::string key, std::string text, std::string locale = "en") {
        texts.push_back({std::move(locale), std::move(key), std::move(text)});
    }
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

std::string_view resolve_text(void* user, std::string_view key, std::string_view locale) noexcept {
    for (const auto& entry : static_cast<Fixture*>(user)->texts) {
        if (entry.locale == locale && entry.key == key) return entry.text;
    }
    return {};
}

DialogueContext make_context(Fixture& fixture) {
    DialogueContext context;
    context.user = &fixture;
    context.read_flag = read_flag;
    context.read_variable = read_variable;
    context.read_chapter = read_chapter;
    context.commit_batch = commit_batch;
    context.resolve_text = resolve_text;
    context.locale = "en";
    return context;
}

DialogueCondition flag_condition(std::string key, bool value = true) {
    return DialogueFlagCondition{.key = std::move(key), .value = value};
}

DialogueCondition variable_condition(std::string key, DialogueCompare compare, i64 value) {
    return DialogueVariableCondition{.key = std::move(key), .compare = compare, .value = value};
}

DialogueEffect flag_effect(std::string key, DialogueFlagOp op) {
    return DialogueFlagEffect{.key = std::move(key), .op = op};
}

DialogueNode line_node(std::string id, std::string text_key, std::string target) {
    return {.id = std::move(id),
            .body = DialogueLine{.speaker_key = {}, .text_key = std::move(text_key), .target = std::move(target)}};
}

DialogueChoice make_choice(std::string id, std::string target, std::vector<DialogueCondition> conditions = {},
                           std::vector<DialogueEffect> effects = {}) {
    std::string text_key = id + ".text";
    return {.id = std::move(id),
            .text_key = std::move(text_key),
            .conditions = std::move(conditions),
            .effects = std::move(effects),
            .target = std::move(target)};
}

DialogueNode choice_node(std::string id, std::string prompt_key, std::vector<DialogueChoice> choices) {
    return {.id = std::move(id),
            .body = DialogueChoiceNode{.prompt_key = std::move(prompt_key), .choices = std::move(choices)}};
}

DialogueNode end_node(std::string id, std::string ending_key) {
    return {.id = std::move(id), .body = DialogueEnd{.ending_key = std::move(ending_key)}};
}

TEST_CASE("DialogueMenu pages localized line text and advances only after the last page") {
    DialogueStory story;
    story.id = "paging";
    story.initial = "opening";
    story.nodes.push_back(line_node("opening", "opening.text", "follow"));
    story.nodes.push_back(line_node("follow", "follow.text", "done"));
    story.nodes.push_back(end_node("done", "done.text"));

    Fixture fixture;
    fixture.add_text("opening.text", "一\n二\n三\n四\n\f五\n六");
    fixture.add_text("done.text", "end");
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());

    DialogueMenu menu;
    menu.lines_per_page = 2;
    REQUIRE(menu.resume(runner.frame()));

    const auto first = menu.page(runner.frame());
    CHECK(first.page == 0u);
    CHECK(first.pages == 3u);
    CHECK(first.text == "一\n二");
    CHECK(first.first);
    CHECK_FALSE(first.last);

    auto result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(result.moved);
    CHECK(menu.page(runner.frame()).text == "三\n四");

    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(menu.page(runner.frame()).text == "五\n六");
    CHECK(menu.page(runner.frame()).last);

    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Advance);
    CHECK(result.choice_id.empty());
    REQUIRE(runner.advance());

    result = menu.step(runner.frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Text);
    const auto fallback = menu.page(runner.frame());
    CHECK(fallback.page == 0u);
    CHECK(fallback.pages == 1u);
    CHECK(fallback.text == "follow.text");
    CHECK(fallback.last);

    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Advance);
    REQUIRE(runner.advance());
    CHECK(runner.status() == DialogueStatus::Ended);

    result = menu.step(runner.frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Ended);
    CHECK(menu.page(runner.frame()).text == "end");
    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Close);
}

TEST_CASE("DialogueMenu pages choice prompts before exposing only available selections") {
    DialogueStory story;
    story.id = "choices";
    story.initial = "ask";
    story.nodes.push_back(
        choice_node("ask", "ask.prompt",
                    {make_choice("locked", "done", {flag_condition("locked_open")}),
                     make_choice("broken", "done", {variable_condition("missing.var", DialogueCompare::Equal, 1)}),
                     make_choice("accept", "done", {}, {flag_effect("accepted", DialogueFlagOp::Set)}),
                     make_choice("leave", "done")}));
    story.nodes.push_back(end_node("done", "done.text"));

    Fixture fixture;
    fixture.flags["locked_open"] = false;
    fixture.flags["accepted"] = false;
    fixture.add_text("ask.prompt", "a\nb\nc\nd\ne");
    fixture.add_text("done.text", "done");
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());

    DialogueMenu menu;
    menu.lines_per_page = 2;
    menu.choices_per_page = 2;
    REQUIRE(menu.resume(runner.frame()));

    auto view = menu.choices(runner.frame());
    CHECK_FALSE(view.open);
    CHECK(view.has_available);
    CHECK(view.selected == 2u);
    CHECK(view.first == 2u);
    CHECK(view.page == 1u);
    CHECK(view.pages == 2u);
    REQUIRE(view.items.size() == 2u);
    CHECK(view.items[0].id == "accept");
    CHECK(view.items[1].id == "leave");
    CHECK(menu.selected_choice(runner.frame()) == "accept");

    auto result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(result.moved);
    CHECK_FALSE(menu.choices(runner.frame()).open);
    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(menu.choices(runner.frame()).open);

    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "accept");
    REQUIRE(runner.choose(result.choice_id));
    CHECK(runner.status() == DialogueStatus::Ended);
    CHECK(fixture.flags["accepted"]);
    CHECK(fixture.commits == 1u);
}

TEST_CASE("DialogueMenu navigates available choices by stable id and refreshes around it") {
    DialogueStory story;
    story.id = "refresh";
    story.initial = "pick";
    story.nodes.push_back(
        choice_node("pick", "pick.prompt",
                    {make_choice("alpha", "done"), make_choice("beta", "done", {flag_condition("beta_open")}),
                     make_choice("gamma", "done", {flag_condition("gamma_open")}), make_choice("delta", "done")}));
    story.nodes.push_back(end_node("done", "done.text"));

    Fixture fixture;
    fixture.flags["beta_open"] = false;
    fixture.flags["gamma_open"] = true;
    fixture.add_text("pick.prompt", "pick");
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());

    DialogueMenu menu;
    menu.choices_per_page = 2;
    REQUIRE(menu.resume(runner.frame()));
    CHECK(menu.selected_choice(runner.frame()) == "alpha");

    auto result = menu.step(runner.frame(), {.down = true});
    CHECK(result.action == DialogueMenu::Action::Wait);
    CHECK(result.moved);
    CHECK(menu.selected_choice(runner.frame()) == "gamma");
    CHECK(menu.choices(runner.frame()).selected == 2u);
    CHECK(menu.choices(runner.frame()).page == 1u);

    result = menu.step(runner.frame(), {.up = true});
    CHECK(result.moved);
    CHECK(menu.selected_choice(runner.frame()) == "alpha");
    CHECK(menu.choices(runner.frame()).page == 0u);

    result = menu.step(runner.frame(), {.up = true});
    CHECK(result.moved);
    CHECK(menu.selected_choice(runner.frame()) == "delta");
    CHECK(menu.choices(runner.frame()).selected == 3u);

    result = menu.step(runner.frame(), {.down = true});
    CHECK(result.moved);
    CHECK(menu.selected_choice(runner.frame()) == "alpha");
    result = menu.step(runner.frame(), {.down = true});
    CHECK(menu.selected_choice(runner.frame()) == "gamma");

    fixture.flags["beta_open"] = true;
    REQUIRE(runner.refresh());
    result = menu.step(runner.frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Choices);
    CHECK(menu.selected_choice(runner.frame()) == "gamma");

    fixture.flags["gamma_open"] = false;
    REQUIRE(runner.refresh());
    result = menu.step(runner.frame(), {});
    CHECK(menu.selected_choice(runner.frame()) == "delta");
    CHECK(menu.choices(runner.frame()).selected == 3u);

    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "delta");
    REQUIRE(runner.choose(result.choice_id));
    CHECK(runner.status() == DialogueStatus::Ended);
}

TEST_CASE("DialogueMenu cancel takes priority and leaves runner state untouched") {
    DialogueStory story;
    story.id = "cancel";
    story.initial = "opening";
    story.nodes.push_back(line_node("opening", "opening.text", "pick"));
    story.nodes.push_back(choice_node(
        "pick", "pick.prompt",
        {make_choice("go", "done", {}, {flag_effect("chosen", DialogueFlagOp::Set)}), make_choice("stay", "done")}));
    story.nodes.push_back(end_node("done", "done.text"));

    Fixture fixture;
    fixture.flags["chosen"] = false;
    fixture.add_text("opening.text", "one\ntwo\nthree");
    fixture.add_text("pick.prompt", "pick");
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());

    DialogueMenu menu;
    menu.lines_per_page = 2;
    REQUIRE(menu.resume(runner.frame()));

    auto result = menu.step(runner.frame(), {.confirm = true, .cancel = true});
    CHECK(result.action == DialogueMenu::Action::Cancel);
    CHECK_FALSE(result.moved);
    CHECK(runner.status() == DialogueStatus::Active);
    CHECK(runner.cursor().node == "opening");
    CHECK(menu.page(runner.frame()).page == 0u);

    REQUIRE(menu.resume(runner.frame()));
    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Advance);
    REQUIRE(runner.advance());

    result = menu.step(runner.frame(), {});
    CHECK(result.mode == DialogueMenu::Mode::Choices);
    const DialogueCursor before = runner.cursor();
    result = menu.step(runner.frame(), {.confirm = true, .cancel = true});
    CHECK(result.action == DialogueMenu::Action::Cancel);
    CHECK(result.choice_id.empty());
    CHECK(runner.cursor() == before);
    CHECK_FALSE(fixture.flags.at("chosen"));

    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "go");
    REQUIRE(runner.choose(result.choice_id));
    CHECK(fixture.flags["chosen"]);
    CHECK(runner.status() == DialogueStatus::Ended);
}

TEST_CASE("DialogueMenu closes blocked and ended frames and rejects non-presentable frames") {
    DialogueFrame empty;
    DialogueMenu menu;
    CHECK_FALSE(menu.resume(empty));
    CHECK(DialogueMenu::mode(empty) == DialogueMenu::Mode::Closed);
    auto result = menu.step(empty, {.confirm = true, .cancel = true});
    CHECK(result.action == DialogueMenu::Action::Wait);
    CHECK(menu.page(empty).pages == 1u);
    CHECK_FALSE(menu.choices(empty).open);

    DialogueFrame branch;
    branch.status = DialogueStatus::Active;
    branch.kind = DialogueNodeKind::Branch;
    CHECK_FALSE(menu.resume(branch));
    result = menu.step(branch, {.cancel = true});
    CHECK(result.action == DialogueMenu::Action::Wait);

    DialogueStory broken;
    broken.id = "broken";
    broken.initial = "bad";
    broken.nodes.push_back(line_node("bad", "bad.text", "missing"));
    Fixture blocked_fixture;
    DialogueRunner blocked_runner(broken, make_context(blocked_fixture));
    CHECK_FALSE(blocked_runner.start());
    CHECK(blocked_runner.status() == DialogueStatus::Blocked);
    CHECK(menu.resume(blocked_runner.frame()));
    CHECK(DialogueMenu::mode(blocked_runner.frame()) == DialogueMenu::Mode::Blocked);
    result = menu.step(blocked_runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Close);
    CHECK(blocked_runner.status() == DialogueStatus::Blocked);

    DialogueStory ending;
    ending.id = "ending";
    ending.initial = "line";
    ending.nodes.push_back(line_node("line", "line.text", "done"));
    ending.nodes.push_back(end_node("done", "done.text"));
    Fixture ending_fixture;
    ending_fixture.add_text("line.text", "line");
    ending_fixture.add_text("done.text", "first\nsecond");
    DialogueRunner ending_runner(ending, make_context(ending_fixture));
    REQUIRE(ending_runner.start());
    REQUIRE(ending_runner.advance());
    CHECK(ending_runner.status() == DialogueStatus::Ended);

    menu.lines_per_page = 1;
    REQUIRE(menu.resume(ending_runner.frame()));
    CHECK(menu.page(ending_runner.frame()).pages == 2u);
    result = menu.step(ending_runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    result = menu.step(ending_runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Close);
    REQUIRE(menu.resume(ending_runner.frame()));
    result = menu.step(ending_runner.frame(), {.cancel = true});
    CHECK(result.action == DialogueMenu::Action::Close);
}

TEST_CASE("DialogueMenu resumes from the runner frame without owning story state") {
    DialogueStory story;
    story.id = "resume";
    story.initial = "intro";
    story.nodes.push_back(line_node("intro", "intro.text", "pick"));
    story.nodes.push_back(choice_node(
        "pick", "pick.prompt",
        {make_choice("alpha", "done", {}, {flag_effect("alpha", DialogueFlagOp::Set)}), make_choice("beta", "done")}));
    story.nodes.push_back(end_node("done", "done.text"));

    Fixture first;
    first.add_text("intro.text", "first\nsecond");
    first.add_text("pick.prompt", "pick");
    DialogueRunner runner(story, make_context(first));
    REQUIRE(runner.start());
    DialogueMenu menu;
    menu.lines_per_page = 1;
    REQUIRE(menu.resume(runner.frame()));
    CHECK(menu.step(runner.frame(), {.confirm = true}).action == DialogueMenu::Action::Page);
    CHECK(menu.page(runner.frame()).page == 1u);
    const DialogueCursor line_cursor = runner.cursor();

    Fixture second;
    second.add_text("intro.text", "first\nsecond");
    second.add_text("pick.prompt", "pick");
    DialogueRunner restored(story, make_context(second));
    REQUIRE(restored.resume(line_cursor));
    DialogueMenu restored_menu;
    restored_menu.lines_per_page = 1;
    REQUIRE(restored_menu.resume(restored.frame()));
    CHECK(restored_menu.page(restored.frame()).page == 0u);
    CHECK(restored_menu.page(restored.frame()).text == "first");
    CHECK(restored_menu.step(restored.frame(), {.confirm = true}).action == DialogueMenu::Action::Page);
    CHECK(restored_menu.step(restored.frame(), {.confirm = true}).action == DialogueMenu::Action::Advance);
    REQUIRE(restored.advance());
    const DialogueCursor pick_cursor = restored.cursor();
    CHECK(pick_cursor.node == "pick");

    Fixture third;
    third.flags["alpha"] = false;
    third.add_text("pick.prompt", "pick");
    DialogueRunner picked(story, make_context(third));
    REQUIRE(picked.resume(pick_cursor));
    DialogueMenu picked_menu;
    REQUIRE(picked_menu.resume(picked.frame()));
    CHECK(picked_menu.choices(picked.frame()).open);
    CHECK(picked_menu.selected_choice(picked.frame()) == "alpha");
    const auto result = picked_menu.step(picked.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Choose);
    CHECK(result.choice_id == "alpha");
    REQUIRE(picked.choose(result.choice_id));
    CHECK(third.flags["alpha"]);
    CHECK(picked.status() == DialogueStatus::Ended);
}

TEST_CASE("DialogueMenu honors unlimited paging and refuses all-unavailable choices") {
    DialogueStory story;
    story.id = "empty";
    story.initial = "ask";
    story.nodes.push_back(
        choice_node("ask", "ask.prompt",
                    {make_choice("one", "done", {flag_condition("off")}),
                     make_choice("two", "done", {variable_condition("missing.var", DialogueCompare::Equal, 0)}),
                     make_choice("three", "done", {flag_condition("off2")})}));
    story.nodes.push_back(end_node("done", "done.text"));

    Fixture fixture;
    fixture.flags["off"] = false;
    fixture.flags["off2"] = false;
    fixture.add_text("ask.prompt", "a\nb\fc");
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());

    DialogueMenu menu;
    menu.lines_per_page = 0;
    menu.choices_per_page = 0;
    REQUIRE(menu.resume(runner.frame()));
    CHECK(menu.page(runner.frame()).pages == 2u);
    CHECK(menu.page(runner.frame()).text == "a\nb");
    auto result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Page);
    CHECK(menu.page(runner.frame()).text == "c");

    auto view = menu.choices(runner.frame());
    CHECK(view.open);
    CHECK_FALSE(view.has_available);
    CHECK(view.selected == 3u);
    CHECK(view.items.size() == 3u);
    CHECK(view.pages == 1u);

    result = menu.step(runner.frame(), {.up = true});
    CHECK_FALSE(result.moved);
    result = menu.step(runner.frame(), {.down = true});
    CHECK_FALSE(result.moved);
    result = menu.step(runner.frame(), {.confirm = true});
    CHECK(result.action == DialogueMenu::Action::Wait);
    CHECK(result.choice_id.empty());
    CHECK(runner.status() == DialogueStatus::Active);
    result = menu.step(runner.frame(), {.cancel = true});
    CHECK(result.action == DialogueMenu::Action::Cancel);
}

TEST_CASE("DialogueMenu paginates choices safely at maximum page sizes") {
    DialogueStory story;
    story.id = "max.pages";
    story.initial = "pick";
    story.nodes.push_back(
        choice_node("pick", "pick.prompt", {make_choice("alpha", "done"), make_choice("beta", "done")}));
    story.nodes.push_back(end_node("done", "done.text"));
    Fixture fixture;
    DialogueRunner runner(story, make_context(fixture));
    REQUIRE(runner.start());

    DialogueMenu menu;
    menu.choices_per_page = std::numeric_limits<usize>::max();
    REQUIRE(menu.resume(runner.frame()));
    auto view = menu.choices(runner.frame());
    CHECK(view.pages == 1u);
    CHECK(view.page == 0u);
    CHECK(view.first == 0u);
    CHECK_EQ(view.items.size(), 2u);
    CHECK(menu.selected_choice(runner.frame()) == "alpha");
    const auto step = menu.step(runner.frame(), {.down = true});
    CHECK(step.moved);
    CHECK(menu.selected_choice(runner.frame()) == "beta");
    view = menu.choices(runner.frame());
    CHECK(view.pages == 1u);
    CHECK(view.selected == 1u);
    CHECK_EQ(view.items.size(), 2u);
}

} // namespace
