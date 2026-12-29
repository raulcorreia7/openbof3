#include <bof3/assets/schema/field_story.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/field/dialogue.hpp>
#include <bof3/systems/field/rock_collision.hpp>

#include <algorithm>
#include <doctest/doctest.h>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace bof3;

struct RockTrace {
    i32 grid_r[4]{1, 1, 1, 1}, height_r[4]{}, code_r[4]{}, probe_r[4]{1, 1, 1, 1};
    i32 grid_n{}, height_n{}, code_n{}, probe_n{}, actor_r{-1}, party_r{-1}, slot{};
    std::string events;

    static i32 Grid(void* c, i32, i32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('g');
        return t->grid_r[t->grid_n++ & 3];
    }
    static i32 Height(void* c, i32, i32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('h');
        return t->height_r[t->height_n++ & 3];
    }
    static i32 Code(void* c, i32, i32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('c');
        return t->code_r[t->code_n++ & 3];
    }
    static i32 Probe(void* c, i32, i32, u32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('p');
        return t->probe_r[t->probe_n++ & 3];
    }
    static i32 FindActor(void* c, i32, i32, i32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('f');
        return t->actor_r;
    }
    static void SignalActor(void* c, i32 s) {
        auto* t = static_cast<RockTrace*>(c);
        t->slot = s;
        t->events.push_back('a');
    }
    static i32 FindParty(void* c, i32, i32, i32) {
        auto* t = static_cast<RockTrace*>(c);
        t->events.push_back('p');
        return t->party_r;
    }
    static void SignalParty(void* c, i32 s) {
        auto* t = static_cast<RockTrace*>(c);
        t->slot = s;
        t->events.push_back('s');
    }
    static void End(void* c) { static_cast<RockTrace*>(c)->events.push_back('e'); }
    static void Loop(void* c) { static_cast<RockTrace*>(c)->events.push_back('l'); }
    static void Draw(void* c) { static_cast<RockTrace*>(c)->events.push_back('d'); }
};

struct DialogueFixture {
    struct TextEntry {
        std::string locale, key, text;
    };
    std::map<std::string, bool, std::less<>> flags;
    std::map<std::string, i64, std::less<>> variables;
    i64 chapter{};
    std::vector<TextEntry> texts;
    u64 commit_calls{};

    void AddText(std::string k, std::string t, std::string loc = "en") {
        texts.push_back({std::move(loc), std::move(k), std::move(t)});
    }
    static bool ReadFlag(void* u, std::string_view k, bool& out) noexcept {
        const auto& m = static_cast<const DialogueFixture*>(u)->flags;
        const auto it = m.find(k);
        return it != m.end() && ((out = it->second), true);
    }
    static bool ReadVar(void* u, std::string_view k, i64& out) noexcept {
        const auto& m = static_cast<const DialogueFixture*>(u)->variables;
        const auto it = m.find(k);
        return it != m.end() && ((out = it->second), true);
    }
    static bool ReadChapter(void* u, i64& out) noexcept {
        out = static_cast<const DialogueFixture*>(u)->chapter;
        return true;
    }
    static bool Commit(void* u, std::span<const DialogueWrite> batch) noexcept {
        auto& f = *static_cast<DialogueFixture*>(u);
        ++f.commit_calls;
        for (const auto& w : batch) {
            if (w.kind == DialogueValueKind::Flag)
                f.flags[std::string(w.key)] = w.flag;
            else if (w.kind == DialogueValueKind::Variable)
                f.variables[std::string(w.key)] = w.value;
            else if (w.kind == DialogueValueKind::Chapter)
                f.chapter = w.value;
            else
                return false;
        }
        return true;
    }
    static std::string_view Resolve(void* u, std::string_view k, std::string_view loc) noexcept {
        for (const auto& e : static_cast<const DialogueFixture*>(u)->texts)
            if (e.locale == loc && e.key == k) return e.text;
        return {};
    }
    DialogueContext Context(std::string_view loc = "en") noexcept {
        return {this, ReadFlag, ReadVar, ReadChapter, Commit, Resolve, loc, 32};
    }
};

TEST_CASE("FieldStory selectors, saturating script vars, SameProgress, and FieldGuard") {
    FieldStory s{};
    s.chapter = 3;
    s.scene = 7;
    s.leader = 5;
    CHECK((s.Test(0x0003, 0, 0) && !s.Test(0x0004, 0, 0)));
    s.chapter.reset();
    CHECK((s.Test(0x0002, 2, 0) && !s.Test(0x0002, 3, 0)));

    s = {};
    s.chapter = 3;
    s.conditions = {FieldStory::LocalFlag(3, 5), FieldStory::LocalFlag(4, 1)};
    CHECK((s.Test(0x0205, 0, 0) && s.Test(FieldStory::LocalFlag(4, 1), 0, 0) &&
           !s.Test(FieldStory::LocalFlag(4, 2), 0, 0)));

    s = {};
    s.chapter = 3;
    s.scene = 7;
    s.leader = 5;
    s.script_vars = {5, 211, 256, 0};
    CHECK((s.Test(0x0305, 0, 0) && s.Test(0x0600, 0, 0) && s.Test(0x04d3, 0, 0) && s.Test(0x0707, 0, 0) &&
           s.Test(0x0802, 0, 2) && s.Test(0x0900, 0, 0) && s.Test(0x0b05, 0, 0) && s.Test(0x0e04, 0, 0) &&
           !s.Test(0x0e02, 0, 0)));

    FieldStory a{};
    a.chapter = 2;
    a.SetScriptVar(2, 4);
    FieldStory b = a;
    b.room = 7;
    CHECK((a.SameProgress(b) && !(a == b)));
    b.script_vars[2] = 5;
    CHECK_FALSE(a.SameProgress(b));
    a.SetScriptVar(3, std::numeric_limits<i32>::max());
    a.IncScriptVar(3, 50);
    CHECK(a.script_vars[3] == std::numeric_limits<i32>::max());
    a.SetScriptVar(3, std::numeric_limits<i32>::min());
    a.IncScriptVar(3, -1);
    CHECK(a.script_vars[3] == std::numeric_limits<i32>::min());

    s = {};
    s.chapter = 2;
    s.conditions = {FieldStory::LocalFlag(2, 4)};
    FieldGuard guard{.clauses = {{{0x0002, 0x0003}}, {{FieldStory::LocalFlag(2, 4)}, true}}};
    CHECK_FALSE(guard.Matches(s, 0, 0));
    s.conditions.clear();
    CHECK(guard.Matches(s, 0, 0));
}

TEST_CASE("RockCollision cell, point walk, edge transform, hit, and projectile rules") {
    RockCollision rules{};
    REQUIRE(rules.Valid());
    RockTrace t{};
    t.grid_r[0] = 0;
    CHECK((rules.cell_blocked(nullptr,
                              {0x10001, 0x1FFFF, 10, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}) &&
           t.events == "g"));
    t = {};
    t.code_r[0] = 0xF0;
    CHECK(rules.cell_blocked(nullptr,
                             {0x10000, 0x10000, 256, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));
    t = {};
    t.code_r[0] = 0xF0;
    CHECK_FALSE(rules.cell_blocked(
        nullptr, {0x10000, 0x10000, 257, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));

    t = {};
    t.height_r[0] = 10;
    t.height_r[1] = 11;
    RockCollision::PointQuery pq{.x = 0x00028000,
                                 .y = 0x00030001,
                                 .actor_z = 10,
                                 .velocity_x = 5,
                                 .context = &t,
                                 .height_probe = &RockTrace::Probe,
                                 .grid = &RockTrace::Grid,
                                 .height_sample = &RockTrace::Height,
                                 .cell_code = &RockTrace::Code};
    CHECK((rules.point_blocked(nullptr, pq, rules) && t.events == "ghcph"));

    t = {};
    t.party_r = 0;
    CHECK((rules.rock_hit(nullptr, {0, 0, &t, &RockTrace::FindActor, &RockTrace::SignalActor, &RockTrace::FindParty,
                                    &RockTrace::SignalParty, &RockTrace::End, &RockTrace::Loop, &RockTrace::Draw}) &&
           t.events == "fpeld"));

    t = {};
    t.height_r[0] = 75;
    RockCollision::ProjectileQuery prq{
        0, 0, 10, &t, &RockTrace::FindActor, &RockTrace::SignalActor, &RockTrace::Height, &RockTrace::Code};
    CHECK((rules.projectile_hit(nullptr, prq) && t.events == "fh"));
    t = {};
    t.height_r[0] = 74;
    t.code_r[0] = 0x111;
    CHECK((rules.projectile_hit(nullptr, prq) && t.events == "fhc"));

    RockCollision custom{};
    static i32 ex = 0;
    static i32 ey = 0;
    custom.point_blocked = [](void*, const RockCollision::PointQuery& q, const RockCollision&) noexcept {
        ex = q.x;
        ey = q.y;
        return true;
    };
    CHECK((custom.blocked_at_edge(nullptr, {.x = 0x00028000, .y = 0x00030000, .direction = RockCollision::kFacingRight},
                                  custom) &&
           ex == 0x00038000 && ey == 0x00030000));
}

TEST_CASE("Dialogue validation, atomic commits, loop guards, cursors, localization, and >255 choices") {
    DialogueStory bad{.id = "",
                      .initial = "missing",
                      .nodes = {{"line", DialogueLine{"", "", "nowhere"}},
                                {"dup", DialogueChoiceNode{"", {}}},
                                {"dup", DialogueBranch{{}}},
                                {"end", DialogueEnd{""}}}};
    const auto diags = Validate(bad);
    auto has = [&](DialogueIssue i) { return std::ranges::any_of(diags, [i](const auto& d) { return d.issue == i; }); };
    CHECK((has(DialogueIssue::EmptyStoryID) && has(DialogueIssue::DuplicateNodeID) &&
           has(DialogueIssue::MissingInitial) && has(DialogueIssue::MissingTarget) &&
           has(DialogueIssue::EmptyChoiceList) && has(DialogueIssue::EmptyBranch) &&
           has(DialogueIssue::EmptyEndingKey)));

    DialogueFixture fx;
    DialogueRunner br(bad, fx.Context());
    CHECK((!br.Valid() && !br.Start() && br.Blocked() == DialogueBlock::MalformedStory));

    DialogueStory story{
        .id = "chain",
        .initial = "hub",
        .nodes = {{"hub",
                   DialogueChoiceNode{
                       "hub.prompt",
                       {{"take",
                         "c.take",
                         {DialogueFlagCondition{"allowed", true},
                          DialogueVariableCondition{"score", DialogueCompare::GreaterEqual, 10}},
                         {DialogueVariableEffect{"score", DialogueVariableOp::Add, 5},
                          DialogueFlagEffect{"brave", DialogueFlagOp::Toggle}, DialogueChapterEffect{3}},
                         "check"},
                        {"overflow",
                         "c.ov",
                         {},
                         {DialogueVariableEffect{"score", DialogueVariableOp::Add, std::numeric_limits<i64>::max()}},
                         "done"}}}},
                  {"check", DialogueBranch{{{{DialogueVariableCondition{"score", DialogueCompare::Equal, 15}},
                                             {DialogueVariableEffect{"score", DialogueVariableOp::Subtract, 4}},
                                             "done"}}}},
                  {"done", DialogueEnd{"ending.done"}}}};
    fx.flags = {{"allowed", true}, {"brave", false}};
    fx.variables = {{"score", 10}};
    fx.AddText("ending.done", "Done.");
    DialogueRunner runner(story, fx.Context());
    REQUIRE(runner.Start());
    CHECK((!runner.Choose("overflow") && runner.Blocked() == DialogueBlock::InvalidEffect && fx.commit_calls == 0));
    REQUIRE((runner.Start() && runner.Choose("take")));
    CHECK((runner.Status() == DialogueStatus::Ended && runner.Frame().text == "Done." && fx.commit_calls == 1 &&
           fx.variables["score"] == 11 && fx.flags["brave"] && fx.chapter == 3));

    DialogueStory loop{
        .id = "loop",
        .initial = "spin",
        .nodes = {{"spin", DialogueBranch{{{{}, {DialogueVariableEffect{"c", DialogueVariableOp::Add, 1}}, "spin"}}}}}};
    fx.commit_calls = 0;
    fx.variables["c"] = 5;
    auto lctx = fx.Context();
    lctx.max_branch_steps = 4;
    DialogueRunner lr(loop, lctx);
    CHECK((!lr.Start() && lr.Blocked() == DialogueBlock::BranchStepLimit && fx.commit_calls == 0));

    DialogueStory wide{.id = "wide", .initial = "root", .nodes = {}};
    std::vector<DialogueChoice> ch;
    for (usize i = 0; i < 300; ++i) {
        const std::string s = std::to_string(i);
        wide.nodes.push_back({"end." + s, DialogueEnd{"ending." + s}});
        ch.push_back({"c." + s, "t." + s, {}, {}, "end." + s});
    }
    wide.nodes.push_back({"root", DialogueChoiceNode{"prompt", std::move(ch)}});
    fx.AddText("prompt", "Prompt EN", "en");
    fx.AddText("prompt", "プロンプト", "ja");
    DialogueRunner en(wide, fx.Context("en"));
    DialogueRunner ja(wide, fx.Context("ja"));
    REQUIRE(en.Start());
    CHECK((en.Frame().text == "Prompt EN" && en.Frame().choices.size() == 300u));
    REQUIRE(ja.Resume(en.Cursor()));
    CHECK((ja.Frame().text == "プロンプト" && ja.Frame().choices.back().text == "t.299" &&
           !ja.Frame().choices.back().resolved));
    REQUIRE(ja.Choose("c.299"));
    CHECK((ja.Status() == DialogueStatus::Ended && ja.Frame().node_id == "end.299"));
    CHECK_FALSE(ja.Resume({.story = "other", .node = "root", .status = DialogueStatus::Active}));
}

} // namespace
