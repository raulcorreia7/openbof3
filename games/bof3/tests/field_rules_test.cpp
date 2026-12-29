// Consolidated field domain rule tests: field triggers, rock collision, and dialogue.

#include <bof3/assets/schema/field_story.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/field/dialogue.hpp>
#include <bof3/systems/field/rock_collision.hpp>

#include <algorithm>
#include <array>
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

// --- Field triggers ---

TEST_CASE("FieldStory selectors, saturating script vars, SameProgress, and FieldGuard") {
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
    CHECK(story.Test(FieldStory::LocalFlag(4, 1), 0, 0));
    CHECK_FALSE(story.Test(FieldStory::LocalFlag(4, 2), 0, 0));

    story = {};
    story.script_vars = {5, -2, 256, 0};
    CHECK(story.Test(0x0305, 0, 0));
    CHECK(story.Test(0x0600, 0, 0));
    story.script_vars[1] = 211;
    CHECK(story.Test(0x04d3, 0, 0));
    story.scene = 7;
    CHECK(story.Test(0x0707, 0, 0));
    CHECK(story.Test(0x0802, 0, 2));
    CHECK(story.Test(0x0900, 0, 0));
    story.leader = 5;
    CHECK(story.Test(0x0b05, 0, 0));
    story.chapter = 3;
    CHECK(story.Test(0x0e04, 0, 0));
    CHECK_FALSE(story.Test(0x0e02, 0, 0));

    FieldStory first;
    first.chapter = 2;
    first.SetScriptVar(2, 4);
    FieldStory second = first;
    second.room = 7;
    CHECK(first.SameProgress(second));
    CHECK_FALSE(first == second);
    second.script_vars[2] = 5;
    CHECK_FALSE(first.SameProgress(second));

    first.SetScriptVar(3, std::numeric_limits<i32>::max());
    first.IncScriptVar(3, 50);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::max());
    first.SetScriptVar(3, std::numeric_limits<i32>::min());
    first.IncScriptVar(3, -1);
    CHECK(first.script_vars[3] == std::numeric_limits<i32>::min());

    story = {};
    story.chapter = 2;
    story.conditions = {FieldStory::LocalFlag(2, 4)};
    FieldGuard guard;
    guard.clauses.push_back({{0x0002, 0x0003}});
    guard.clauses.push_back({{FieldStory::LocalFlag(2, 4)}, true});
    CHECK_FALSE(guard.Matches(story, 0, 0));
    story.conditions.clear();
    CHECK(guard.Matches(story, 0, 0));
}

// --- Rock collision ---

struct RockTrace {
    i32 grid_r[4]{1, 1, 1, 1}, height_r[4]{}, code_r[4]{}, probe_r[4]{1, 1, 1, 1};
    i32 grid_n{}, height_n{}, code_n{}, probe_n{}, actor_r{-1}, party_r{-1}, slot{};
    i32 last_x{}, last_y{}, last_cx{}, last_cy{};
    std::string events;

    static i32 Grid(void* c, i32 x, i32 y) {
        auto* t = static_cast<RockTrace*>(c);
        t->last_cx = x;
        t->last_cy = y;
        t->events.push_back('g');
        return t->grid_r[t->grid_n++ & 3];
    }
    static i32 Height(void* c, i32 x, i32 y) {
        auto* t = static_cast<RockTrace*>(c);
        t->last_x = x;
        t->last_y = y;
        t->events.push_back('h');
        return t->height_r[t->height_n++ & 3];
    }
    static i32 Code(void* c, i32 x, i32 y) {
        auto* t = static_cast<RockTrace*>(c);
        t->last_cx = x;
        t->last_cy = y;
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

TEST_CASE("RockCollision cell, point walk, edge transform, hit, and projectile rules") {
    RockCollision rules{};
    REQUIRE(rules.Valid());
    RockTrace t{};

    // Cell test: empty grid short-circuits; cliff accepts drop <= 256 only.
    t.grid_r[0] = 0;
    CHECK(rules.cell_blocked(nullptr,
                             {0x10001, 0x1FFFF, 10, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));
    CHECK(t.events == "g");
    t = {};
    t.code_r[0] = 0xF0;
    CHECK(rules.cell_blocked(nullptr,
                             {0x10000, 0x10000, 256, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));
    t = {};
    t.code_r[0] = 0xF0;
    CHECK_FALSE(rules.cell_blocked(
        nullptr, {0x10000, 0x10000, 257, &t, &RockTrace::Grid, &RockTrace::Height, &RockTrace::Code}));

    // Point walk: uneven ground above rock blocks before next cell.
    t = {};
    t.height_r[0] = 10;
    t.height_r[1] = 11;
    RockCollision::PointQuery pq{};
    pq.x = 0x00028000;
    pq.y = 0x00030001;
    pq.velocity_x = 5;
    pq.actor_z = 10;
    pq.context = &t;
    pq.height_probe = &RockTrace::Probe;
    pq.grid = &RockTrace::Grid;
    pq.height_sample = &RockTrace::Height;
    pq.cell_code = &RockTrace::Code;
    CHECK(rules.point_blocked(nullptr, pq, rules));
    CHECK(t.events == "ghcph");

    // Rock hit prefers actor, then party, and skips signal on slot 0.
    t = {};
    t.actor_r = -1;
    t.party_r = 0;
    RockCollision::HitQuery hq{0,
                               0,
                               &t,
                               &RockTrace::FindActor,
                               &RockTrace::SignalActor,
                               &RockTrace::FindParty,
                               &RockTrace::SignalParty,
                               &RockTrace::End,
                               &RockTrace::Loop,
                               &RockTrace::Draw};
    CHECK(rules.rock_hit(nullptr, hq));
    CHECK(t.events == "fpeld");

    // Projectile hit: height > leader_z + 64 blocks before cell code; low byte 0x11 hits.
    t = {};
    t.height_r[0] = 75;
    RockCollision::ProjectileQuery prq{
        0, 0, 10, &t, &RockTrace::FindActor, &RockTrace::SignalActor, &RockTrace::Height, &RockTrace::Code};
    CHECK(rules.projectile_hit(nullptr, prq));
    CHECK(t.events == "fh");
    t = {};
    t.height_r[0] = 74;
    t.code_r[0] = 0x111;
    CHECK(rules.projectile_hit(nullptr, prq));
    CHECK(t.events == "fhc");

    // Edge transform shifts only when active cardinal half-cell bit matches.
    RockCollision custom{};
    static i32 ex = 0;
    static i32 ey = 0;
    custom.point_blocked = [](void*, const RockCollision::PointQuery& q, const RockCollision&) noexcept {
        ex = q.x;
        ey = q.y;
        return true;
    };
    RockCollision::PointQuery edge{};
    edge.x = 0x00028000;
    edge.y = 0x00030000;
    edge.direction = RockCollision::kFacingRight;
    CHECK(custom.blocked_at_edge(nullptr, edge, custom));
    CHECK(ex == 0x00038000);
    CHECK(ey == 0x00030000);
}

// --- Dialogue & DialogueMenu (inline fixture) ---

struct DialogueFixture {
    struct TextEntry {
        std::string locale, key, text;
    };
    std::map<std::string, bool, std::less<>> flags;
    std::map<std::string, i64, std::less<>> variables;
    i64 chapter{};
    std::vector<TextEntry> texts;
    std::vector<DialogueWrite> writes;
    u64 commit_calls{};
    bool reject_commit{};

    void AddText(std::string key, std::string text, std::string locale = "en") {
        texts.push_back({std::move(locale), std::move(key), std::move(text)});
    }
    static bool ReadFlag(void* u, std::string_view k, bool& out) noexcept {
        const auto& f = *static_cast<const DialogueFixture*>(u);
        const auto it = f.flags.find(k);
        if (it == f.flags.end()) return false;
        out = it->second;
        return true;
    }
    static bool ReadVar(void* u, std::string_view k, i64& out) noexcept {
        const auto& f = *static_cast<const DialogueFixture*>(u);
        const auto it = f.variables.find(k);
        if (it == f.variables.end()) return false;
        out = it->second;
        return true;
    }
    static bool ReadChapter(void* u, i64& out) noexcept {
        out = static_cast<const DialogueFixture*>(u)->chapter;
        return true;
    }
    static bool Commit(void* u, std::span<const DialogueWrite> batch) noexcept {
        auto& f = *static_cast<DialogueFixture*>(u);
        ++f.commit_calls;
        if (f.reject_commit) return false;
        f.writes.assign(batch.begin(), batch.end());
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
        for (const auto& e : static_cast<const DialogueFixture*>(u)->texts) {
            if (e.locale == loc && e.key == k) return e.text;
        }
        return {};
    }
    DialogueContext Context(std::string_view locale = "en") noexcept {
        return {this, ReadFlag, ReadVar, ReadChapter, Commit, Resolve, locale, 32};
    }
};

DialogueNode DLine(std::string id, std::string text_key, std::string target, std::string speaker = {}) {
    return {std::move(id), DialogueLine{std::move(speaker), std::move(text_key), std::move(target)}};
}
DialogueNode DEnd(std::string id, std::string ending_key) {
    return {std::move(id), DialogueEnd{std::move(ending_key)}};
}
DialogueChoice DChoice(std::string id, std::string text_key, std::string target,
                       std::vector<DialogueCondition> conds = {}, std::vector<DialogueEffect> fx = {}) {
    return {std::move(id), std::move(text_key), std::move(conds), std::move(fx), std::move(target)};
}
DialogueNode DChoose(std::string id, std::string prompt_key, std::vector<DialogueChoice> choices) {
    return {std::move(id), DialogueChoiceNode{std::move(prompt_key), std::move(choices)}};
}
DialogueNode DBranch(std::string id, std::vector<DialogueBranchEdge> edges) {
    return {std::move(id), DialogueBranch{std::move(edges)}};
}

TEST_CASE("Dialogue validates malformed stories and stages atomic choice/branch commits") {
    DialogueStory bad;
    bad.initial = "missing";
    bad.nodes.push_back(DLine("line", "", "nowhere"));
    bad.nodes.push_back(DChoose("dup", "", {}));
    bad.nodes.push_back(DBranch("dup", {}));
    bad.nodes.push_back(DEnd("end", ""));
    const auto diags = Validate(bad);
    const auto has = [&](DialogueIssue issue) {
        return std::ranges::any_of(diags, [issue](const auto& d) { return d.issue == issue; });
    };
    CHECK(has(DialogueIssue::EmptyStoryID));
    CHECK(has(DialogueIssue::DuplicateNodeID));
    CHECK(has(DialogueIssue::MissingInitial));
    CHECK(has(DialogueIssue::MissingTarget));
    CHECK(has(DialogueIssue::EmptyChoiceList));
    CHECK(has(DialogueIssue::EmptyBranch));
    CHECK(has(DialogueIssue::EmptyEndingKey));

    DialogueFixture fx;
    DialogueRunner bad_runner(bad, fx.Context());
    CHECK_FALSE(bad_runner.Valid());
    CHECK_FALSE(bad_runner.Start());
    CHECK(bad_runner.Blocked() == DialogueBlock::MalformedStory);

    DialogueStory story;
    story.id = "chain";
    story.initial = "hub";
    story.nodes.push_back(DChoose(
        "hub", "hub.prompt",
        {DChoice("take", "c.take", "check",
                 {DialogueFlagCondition{"allowed", true},
                  DialogueVariableCondition{"score", DialogueCompare::GreaterEqual, 10}},
                 {DialogueVariableEffect{"score", DialogueVariableOp::Add, 5},
                  DialogueFlagEffect{"brave", DialogueFlagOp::Toggle}, DialogueChapterEffect{3}}),
         DChoice("overflow", "c.ov", "done", {},
                 {DialogueVariableEffect{"score", DialogueVariableOp::Add, std::numeric_limits<i64>::max()}})}));
    story.nodes.push_back(DBranch("check", {{
                                               {DialogueVariableCondition{"score", DialogueCompare::Equal, 15}},
                                               {DialogueVariableEffect{"score", DialogueVariableOp::Subtract, 4}},
                                               "done",
                                           }}));
    story.nodes.push_back(DEnd("done", "ending.done"));

    fx.flags = {{"allowed", true}, {"brave", false}};
    fx.variables = {{"score", 10}};
    fx.AddText("ending.done", "Done.");
    DialogueRunner runner(story, fx.Context());
    REQUIRE(runner.Start());
    CHECK_FALSE(runner.Choose("overflow"));
    CHECK(runner.Blocked() == DialogueBlock::InvalidEffect);
    CHECK(fx.commit_calls == 0);

    REQUIRE(runner.Start());
    REQUIRE(runner.Choose("take"));
    CHECK(runner.Status() == DialogueStatus::Ended);
    CHECK(runner.Frame().text == "Done.");
    CHECK(fx.commit_calls == 1);
    CHECK(fx.variables["score"] == 11);
    CHECK(fx.flags["brave"]);
    CHECK(fx.chapter == 3);
}

TEST_CASE("Dialogue guards branch loops, round-trips cursors, localizes, and scales past 255 choices") {
    DialogueStory loop;
    loop.id = "loop";
    loop.initial = "spin";
    loop.nodes.push_back(DBranch("spin", {{{}, {DialogueVariableEffect{"c", DialogueVariableOp::Add, 1}}, "spin"}}));
    DialogueFixture fx;
    fx.variables["c"] = 5;
    auto ctx = fx.Context();
    ctx.max_branch_steps = 4;
    DialogueRunner loop_runner(loop, ctx);
    CHECK_FALSE(loop_runner.Start());
    CHECK(loop_runner.Blocked() == DialogueBlock::BranchStepLimit);
    CHECK(fx.commit_calls == 0);

    DialogueStory wide;
    wide.id = "wide";
    wide.initial = "root";
    std::vector<DialogueChoice> choices;
    for (usize i = 0; i < 300; ++i) {
        const std::string s = std::to_string(i);
        wide.nodes.push_back(DEnd("end." + s, "ending." + s));
        choices.push_back(DChoice("c." + s, "t." + s, "end." + s));
    }
    wide.nodes.push_back(DChoose("root", "prompt", std::move(choices)));
    fx.AddText("prompt", "Prompt EN", "en");
    fx.AddText("prompt", "プロンプト", "ja");

    DialogueRunner en_runner(wide, fx.Context("en"));
    REQUIRE(en_runner.Start());
    CHECK(en_runner.Frame().text == "Prompt EN");
    CHECK(en_runner.Frame().choices.size() == 300u);
    const DialogueCursor saved = en_runner.Cursor();

    DialogueRunner ja_runner(wide, fx.Context("ja"));
    REQUIRE(ja_runner.Resume(saved));
    CHECK(ja_runner.Frame().text == "プロンプト");
    CHECK(ja_runner.Frame().choices.back().text == "t.299");
    CHECK_FALSE(ja_runner.Frame().choices.back().resolved);
    REQUIRE(ja_runner.Choose("c.299"));
    CHECK(ja_runner.Status() == DialogueStatus::Ended);
    CHECK(ja_runner.Frame().node_id == "end.299");
    CHECK_FALSE(ja_runner.Resume({.story = "other", .node = "root", .status = DialogueStatus::Active}));
}

} // namespace
