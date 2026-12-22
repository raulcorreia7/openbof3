#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <bof3/ui_art.hpp>
#include <engine/base/io/vfs.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "sys/dialogue/dialogue_session.hpp"
#include "sys/flags.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <expected>
#include <filesystem>
#include <fstream>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace sim;
using namespace core;

constexpr std::string_view kOrchardPath = "narratives/orchard.toml";
constexpr std::string_view kV2Path = "narratives/v2.toml";
constexpr std::string_view kBrokenPath = "narratives/broken.toml";
constexpr std::string_view kInvalidChoicePath = "narratives/invalid_choice.toml";
constexpr std::string_view kStockPath = "narratives/stock.toml";

constexpr std::string_view kArrivalEn = "Mira: The gate is open.\nBeyond it: apples\nwait for harvest.\fA second page.";
constexpr std::string_view kAskEn = "What will you do?\nThink.\nEnd.";
constexpr std::string_view kAskV2En = "What now?\nDecide.";
constexpr std::string_view kBrokenStory = "version = 2\nid = \"bad\"\ninitial = \"x\"\nnodes = []\n";

constexpr std::string_view kInvalidChoiceStory = R"toml(
version = 1
id = "invalid_choice"
initial = "pick"

[[nodes]]
id = "pick"
kind = "choice"
prompt = "pick.prompt"

[[nodes.choices]]
id = "bad"
text = "pick.bad"
next = "done"
conditions = [{ flag = "999999", value = true }]

[[nodes.choices]]
id = "good"
text = "pick.good"
next = "done"

[[nodes]]
id = "done"
kind = "end"
ending = "pick.end"
)toml";

constexpr std::string_view kStockStory = R"toml(
version = 1
id = "stock_binding"
initial = "line"

[[nodes]]
id = "line"
kind = "line"
text = "stock.line"
next = "pick"

[[nodes]]
id = "pick"
kind = "choice"
prompt = "stock.prompt"

[[nodes.choices]]
id = "commit"
text = "stock.commit"
next = "done"
effects = [
    { flag = "600", op = "set" },
    { variable = "2", op = "add", value = 5 },
    { flag = "named_flag", op = "set" },
    { variable = "named_var", op = "add", value = 2 },
    { chapter = 7 },
]

[[nodes]]
id = "done"
kind = "end"
ending = "stock.end"
)toml";

std::string ReadFixture() {
    const auto path = std::filesystem::path{TESTS_DIR} / "fixtures" / "dialogue.toml";
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.good());
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

std::vector<byte> BytesOf(std::string_view text) {
    std::vector<byte> bytes(text.size());
    for (usize i = 0u; i < text.size(); ++i) bytes[i] = static_cast<byte>(static_cast<unsigned char>(text[i]));
    return bytes;
}

io::Vfs MakeLibrary(std::vector<io::NamedBytes> files) {
    io::Vfs library;
    auto mount = io::MakeMemoryMount(std::move(files));
    REQUIRE_MESSAGE(mount.has_value(), "memory mount failed");
    (void)library.Add(std::move(*mount));
    return library;
}

void RequireOk(const std::expected<void, std::string>& result) {
    const std::string message = result ? std::string{} : result.error();
    REQUIRE_MESSAGE(result.has_value(), message);
}

void ReplaceAll(std::string& text, std::string_view from, std::string_view to) {
    usize position = 0u;
    while ((position = text.find(from.data(), position, from.size())) != std::string::npos) {
        text.replace(position, from.size(), to.data(), to.size());
        position += to.size();
    }
}

struct TextEntry {
    std::string locale;
    std::string key;
    std::string text;
};

struct Texts {
    std::vector<TextEntry> entries;
    usize calls = 0u;

    void Add(std::string_view locale, std::string_view key, std::string_view text) {
        entries.push_back({std::string(locale), std::string(key), std::string(text)});
    }
};

std::string_view ResolveText(void* user, std::string_view key, std::string_view locale) noexcept {
    auto& texts = *static_cast<Texts*>(user);
    ++texts.calls;
    for (const auto& entry : texts.entries) {
        if (entry.locale == locale && entry.key == key) return entry.text;
    }
    return {};
}

void AddOrchardTexts(Texts& texts) {
    texts.Add("en", "mira", "Mira");
    texts.Add("en", "orchard.arrival", kArrivalEn);
    texts.Add("en", "orchard.ask", kAskEn);
    texts.Add("en", "orchard.ask.v2", kAskV2En);
    texts.Add("en", "orchard.choice.share", "Share an apple");
    texts.Add("en", "orchard.choice.keep", "Keep the apple");
    texts.Add("en", "orchard.choice.leave", "Leave");
    texts.Add("en", "orchard.trusted", "Trusted.");
    texts.Add("en", "orchard.farewell", "Farewell.");
    texts.Add("en", "orchard.ending", "The End");
}

bool InDialogueBand(u32 layer) noexcept {
    return layer >= DialogueSession::kPanelLayer && layer <= DialogueSession::kCursorLayer;
}

bool HasLabel(const RenderFrameOutput& frame, std::string_view text) {
    return std::ranges::any_of(frame.labels,
                               [text](const RenderLabel& line) { return std::string_view(line.text) == text; });
}

std::vector<RenderImage> CursorArt() {
    std::vector<RenderImage> art(std::to_underlying(UIArt::Cursor) + 1u);
    auto& cursor = art[std::to_underlying(UIArt::Cursor)];
    cursor.width = 4u;
    cursor.height = 4u;
    cursor.rgba.assign(4u * 4u * 4u, byte{0xFF});
    return art;
}

RenderFrameOutput DrawSession(const DialogueSession& session, std::span<const RenderImage> art) {
    RenderFrameOutput frame;
    frame.window_style = 0u;
    session.Render(frame, art, 4.0f / 3.0f);
    return frame;
}

void CheckDialogueBand(const RenderFrameOutput& frame) {
    CHECK(std::ranges::any_of(frame.quads, [](const RenderQuad2D& quad) { return InDialogueBand(quad.layer); }));
    CHECK(std::ranges::any_of(frame.triangles,
                              [](const RenderTriangle& triangle) { return InDialogueBand(triangle.layer); }));
    CHECK(std::ranges::any_of(frame.labels, [](const RenderLabel& line) { return InDialogueBand(line.layer); }));
    for (const auto& quad : frame.quads) CHECK(InDialogueBand(quad.layer));
    for (const auto& triangle : frame.triangles) CHECK(InDialogueBand(triangle.layer));
    for (const auto& line : frame.labels) CHECK(InDialogueBand(line.layer));
    for (const auto& image : frame.images) CHECK(InDialogueBand(image.layer));
}

DialogueWrite FlagWrite(std::string_view key, bool value) {
    return {.key = key, .kind = DialogueValueKind::Flag, .flag = value};
}

DialogueWrite VariableWrite(std::string_view key, i64 value) {
    return {.value = value, .key = key, .kind = DialogueValueKind::Variable};
}

TEST_CASE("Dialogue session drives input, branches and renders in its own layer band") {
    const std::string orchard = ReadFixture();
    std::string v2(orchard);
    ReplaceAll(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    const auto library = MakeLibrary({
        {std::string(kOrchardPath), BytesOf(orchard)},
        {std::string(kV2Path), BytesOf(v2)},
        {std::string(kInvalidChoicePath), BytesOf(kInvalidChoiceStory)},
    });

    Texts texts;
    AddOrchardTexts(texts);
    ScenarioState scene{.scenario_id = 1, .variables = {10, 20, 30, 40}};
    FlagStore flags;
    DialogueSession session(scene, flags, 700u, "en");
    session.SetTextResolver(ResolveText, &texts);
    REQUIRE(session.StoryPath().empty());

    RequireOk(session.Load(library, kOrchardPath));
    CHECK(session.Loaded());
    CHECK_FALSE(session.Presenting());
    CHECK(session.Status() == DialogueStatus::Empty);
    REQUIRE(session.Start());
    CHECK(session.Presenting());
    CHECK_EQ(session.Frame().node_id, "arrival");
    CHECK(session.Frame().text_resolved);
    CHECK_EQ(session.Frame().speaker, "Mira");
    CHECK_EQ(session.Frame().text, kArrivalEn);

    const auto art = CursorArt();
    RenderFrameOutput frame = DrawSession(session, art);
    CheckDialogueBand(frame);
    CHECK(HasLabel(frame, "Mira"));
    CHECK(HasLabel(frame, "Mira: The gate is open."));
    CHECK(HasLabel(frame, "wait for harvest."));
    CHECK(std::ranges::any_of(frame.labels,
                              [](const RenderLabel& line) { return line.layer == DialogueSession::kTextLayer; }));
    CHECK(std::ranges::any_of(frame.triangles, [](const RenderTriangle& triangle) {
        return triangle.layer == DialogueSession::kPanelLayer;
    }));

    const usize resolver_calls = texts.calls;
    const DialogueCursor before_idle = session.Cursor();
    CHECK_FALSE(session.Tick(InputSnapshot{}));
    CHECK_FALSE(session.Tick(InputSnapshot{.held_mask = HostInputConfirm}));
    CHECK_EQ(texts.calls, resolver_calls);
    CHECK(session.Cursor() == before_idle);

    CHECK(session.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(session.Bundle().Page().page, 1u);
    frame = DrawSession(session, art);
    CHECK(HasLabel(frame, "A second page."));
    CHECK_FALSE(HasLabel(frame, "Mira: The gate is open."));

    CHECK(session.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(session.Frame().node_id, "ask");
    auto choices = session.Bundle().Choices();
    REQUIRE(choices.open);
    REQUIRE_EQ(choices.items.size(), 3u);
    CHECK_EQ(choices.selected, 0u);

    frame = DrawSession(session, art);
    CHECK(HasLabel(frame, "What will you do?"));
    CHECK(HasLabel(frame, "Share an apple"));
    CHECK(HasLabel(frame, "Keep the apple"));
    CHECK(HasLabel(frame, "Leave"));
    CHECK(std::ranges::any_of(frame.images,
                              [](const RenderImage& image) { return image.layer == DialogueSession::kCursorLayer; }));
    CheckDialogueBand(frame);

    const DialogueWrite dismiss[] = {FlagWrite("dismissed", true)};
    REQUIRE(session.State()->Commit(dismiss));
    REQUIRE(session.Refresh());
    choices = session.Bundle().Choices();
    REQUIRE_EQ(choices.items.size(), 3u);
    CHECK(choices.items[2].state == DialogueChoiceState::Unavailable);

    CHECK(session.Tick(InputSnapshot{.pressed_mask = HostInputDown}));
    CHECK_EQ(session.Bundle().SelectedChoice(), "keep");
    CHECK(session.Tick(InputSnapshot{.pressed_mask = HostInputDown}));
    CHECK_EQ(session.Bundle().SelectedChoice(), "share");
    const DialogueCursor before_invalid = session.Cursor();
    CHECK_FALSE(session.Choose("leave"));
    CHECK_FALSE(session.Choose("missing"));
    CHECK(session.Cursor() == before_invalid);

    const DialogueWrite allow[] = {FlagWrite("dismissed", false)};
    REQUIRE(session.State()->Commit(allow));
    REQUIRE(session.Refresh());
    CHECK(session.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(session.Frame().node_id, "trusted");
    CHECK_EQ(session.Frame().text, "Trusted.");
    CHECK_EQ(scene.scenario_id, 2);
    CHECK_EQ(scene.variables, (std::vector<i32>{10, 20, 30, 40}));
    bool shared = false;
    REQUIRE(session.State()->ReadFlag("shared_apple", shared));
    CHECK(shared);
    bool blessed = false;
    REQUIRE(session.State()->ReadFlag("orchard_blessed", blessed));
    CHECK(blessed);
    i64 trust = 0;
    REQUIRE(session.State()->ReadVariable("trust", trust));
    CHECK_EQ(trust, 1);

    CHECK(session.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK(session.Status() == DialogueStatus::Ended);
    CHECK_EQ(session.Frame().ending_key, "orchard.ending");
    CHECK_EQ(session.Frame().text, "The End");
    CHECK(session.Presenting());
    frame = DrawSession(session, art);
    CHECK(HasLabel(frame, "The End"));

    CHECK(session.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_FALSE(session.Presenting());
    frame = DrawSession(session, art);
    CHECK(frame.quads.empty());
    CHECK(frame.triangles.empty());
    CHECK(frame.labels.empty());
    CHECK(frame.images.empty());

    ScenarioState invalid_scene{.scenario_id = 1, .variables = {}};
    FlagStore invalid_flags;
    DialogueSession invalid(invalid_scene, invalid_flags, 700u, "en");
    RequireOk(invalid.Load(library, kInvalidChoicePath));
    REQUIRE(invalid.Start());
    CHECK_EQ(invalid.Frame().node_id, "pick");
    choices = invalid.Bundle().Choices();
    REQUIRE_EQ(choices.items.size(), 2u);
    CHECK(choices.items[0].state == DialogueChoiceState::Invalid);
    CHECK(choices.items[1].state == DialogueChoiceState::Available);
    CHECK_EQ(choices.selected, 1u);
    CHECK_FALSE(invalid.Choose("missing"));
    CHECK(invalid.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK(invalid.Status() == DialogueStatus::Ended);
    CHECK_EQ(invalid.Frame().node_id, "done");
}

TEST_CASE("Dialogue session keeps two worlds independent and preserves story on failure") {
    const std::string orchard = ReadFixture();
    std::string v2(orchard);
    ReplaceAll(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    const auto library = MakeLibrary({
        {std::string(kOrchardPath), BytesOf(orchard)},
        {std::string(kV2Path), BytesOf(v2)},
        {std::string(kBrokenPath), BytesOf(kBrokenStory)},
    });

    Texts texts;
    AddOrchardTexts(texts);
    ScenarioState scene_a{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore flags_a;
    DialogueSession a(scene_a, flags_a, 700u, "en");
    a.SetTextResolver(ResolveText, &texts);
    ScenarioState scene_b{.scenario_id = 1, .variables = {9, 8, 7, 6}};
    FlagStore flags_b;
    DialogueSession b(scene_b, flags_b, 700u, "en");
    b.SetTextResolver(ResolveText, &texts);

    RequireOk(b.Load(library));
    CHECK_FALSE(b.OptedIn());
    CHECK_FALSE(b.Loaded());
    CHECK_FALSE(b.Presenting());
    CHECK_FALSE(b.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    RenderFrameOutput untouched = DrawSession(b, {});
    CHECK(untouched.quads.empty());
    CHECK(untouched.triangles.empty());
    CHECK(untouched.labels.empty());
    CHECK(untouched.images.empty());
    CHECK_EQ(scene_b.scenario_id, 1);
    CHECK_EQ(scene_b.variables, (std::vector<i32>{9, 8, 7, 6}));
    CHECK(flags_b.words.empty());

    auto failed = b.Load(library, "narratives/missing.toml");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().starts_with("narratives/missing.toml: "));
    CHECK_FALSE(b.Loaded());
    CHECK_FALSE(b.OptedIn());
    CHECK_FALSE(b.Presenting());
    failed = b.Load(library, kBrokenPath);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().starts_with(std::string(kBrokenPath) + ": "));
    CHECK(failed.error().find("dialogue:") != std::string::npos);
    CHECK_FALSE(b.Loaded());
    CHECK_FALSE(b.OptedIn());
    CHECK_EQ(scene_b.scenario_id, 1);
    CHECK(flags_b.words.empty());

    RequireOk(a.Load(library, kOrchardPath));
    REQUIRE(a.Start());
    REQUIRE(a.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    REQUIRE(a.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(a.Frame().node_id, "ask");
    const DialogueWrite named[] = {FlagWrite("dismissed", true), VariableWrite("trust", 5)};
    REQUIRE(a.State()->Commit(named));
    REQUIRE(a.Refresh());
    const DialogueCursor saved_cursor = a.Cursor();

    failed = a.Reload(library, kBrokenPath);
    REQUIRE_FALSE(failed.has_value());
    CHECK(a.Loaded());
    CHECK(a.Presenting());
    CHECK(a.Cursor() == saved_cursor);
    CHECK_EQ(a.StoryPath(), std::string_view(kOrchardPath));
    RequireOk(a.Reload(library));
    CHECK(a.Loaded());
    CHECK(a.Presenting());
    CHECK(a.Cursor() == saved_cursor);
    CHECK_EQ(a.Frame().node_id, "ask");
    CHECK_EQ(a.Frame().text_key, "orchard.ask");
    bool dismissed = false;
    i64 trust = 0;
    REQUIRE(a.State()->ReadFlag("dismissed", dismissed));
    CHECK(dismissed);
    REQUIRE(a.State()->ReadVariable("trust", trust));
    CHECK_EQ(trust, 5);
    RenderFrameOutput still_drawn = DrawSession(a, {});
    CHECK(HasLabel(still_drawn, "What will you do?"));

    RequireOk(a.Reload(library, kV2Path));
    CHECK(a.Loaded());
    CHECK(a.Cursor() == saved_cursor);
    CHECK_EQ(a.Frame().node_id, "ask");
    CHECK_EQ(a.Frame().text_key, "orchard.ask.v2");
    CHECK_EQ(a.Frame().text, kAskV2En);
    REQUIRE(a.State()->ReadFlag("dismissed", dismissed));
    CHECK(dismissed);
    REQUIRE(a.State()->ReadVariable("trust", trust));
    CHECK_EQ(trust, 5);

    RequireOk(a.Load(library, ""));
    CHECK(a.Loaded());
    CHECK(a.Cursor() == saved_cursor);
    CHECK_EQ(a.Frame().text_key, "orchard.ask.v2");

    REQUIRE(a.Choose("share"));
    CHECK_EQ(a.Frame().node_id, "trusted");
    CHECK_EQ(scene_a.scenario_id, 2);
    REQUIRE(a.State()->ReadVariable("trust", trust));
    CHECK_EQ(trust, 6);
    bool shared = false;
    REQUIRE(a.State()->ReadFlag("shared_apple", shared));
    CHECK(shared);
    bool blessed = false;
    REQUIRE(a.State()->ReadFlag("orchard_blessed", blessed));
    CHECK(blessed);

    REQUIRE(a.Resume(saved_cursor));
    CHECK(a.Presenting());
    CHECK(a.Cursor() == saved_cursor);
    CHECK_EQ(a.Frame().node_id, "ask");
    CHECK_EQ(a.Frame().text_key, "orchard.ask.v2");
    const DialogueCursor before_bad = a.Cursor();
    CHECK_FALSE(a.Resume(DialogueCursor{.story = "other", .node = "ask", .status = DialogueStatus::Active}));
    CHECK_FALSE(a.Resume(DialogueCursor{.story = "orchard_gate", .node = "missing", .status = DialogueStatus::Active}));
    CHECK(a.Cursor() == before_bad);
    CHECK_EQ(a.Frame().node_id, "ask");

    RequireOk(b.Load(library, kOrchardPath));
    REQUIRE(b.Start());
    REQUIRE(b.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    REQUIRE(b.Tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(b.Frame().node_id, "ask");
    REQUIRE(b.Choose("keep"));
    CHECK_EQ(b.Frame().node_id, "farewell");
    CHECK_EQ(b.Frame().text, "Farewell.");
    CHECK_EQ(scene_b.scenario_id, 1);
    CHECK_EQ(scene_b.variables, (std::vector<i32>{9, 8, 7, 6}));
    CHECK_EQ(scene_a.variables, (std::vector<i32>{1, 2, 3, 4}));
    bool kept = false;
    REQUIRE(b.State()->ReadFlag("kept_apple", kept));
    CHECK(kept);
    bool b_shared = true;
    REQUIRE(b.State()->ReadFlag("shared_apple", b_shared));
    CHECK_FALSE(b_shared);
    i64 b_trust = 0;
    REQUIRE(b.State()->ReadVariable("trust", b_trust));
    CHECK_EQ(b_trust, -1);
    bool a_kept = true;
    REQUIRE(a.State()->ReadFlag("kept_apple", a_kept));
    CHECK_FALSE(a_kept);
    bool a_dismissed = false;
    REQUIRE(a.State()->ReadFlag("dismissed", a_dismissed));
    CHECK(a_dismissed);
    bool b_dismissed = true;
    REQUIRE(b.State()->ReadFlag("dismissed", b_dismissed));
    CHECK_FALSE(b_dismissed);
}

TEST_CASE("Dialogue session binds stock flags, variables and chapter to the authoritative world") {
    const auto library = MakeLibrary({{std::string(kStockPath), BytesOf(kStockStory)}});
    ScenarioState scene{.scenario_id = 1, .variables = {10, 20, 30}};
    FlagStore flags;
    DialogueSession session(scene, flags, 700u, "en");
    RequireOk(session.Load(library, kStockPath));
    REQUIRE(session.Start());
    CHECK_EQ(session.Frame().node_id, "line");
    REQUIRE(session.Advance());
    CHECK_EQ(session.Frame().node_id, "pick");
    REQUIRE(session.Choose("commit"));
    CHECK(session.Status() == DialogueStatus::Ended);
    CHECK_EQ(session.Frame().node_id, "done");
    CHECK(flags.Test(600u));
    CHECK_FALSE(flags.Test(601u));
    CHECK_EQ(scene.variables[2], 35);
    CHECK_EQ(scene.scenario_id, 7);
    const auto named_flags = session.State()->NamedFlags();
    REQUIRE_EQ(named_flags.size(), 1u);
    CHECK_EQ(named_flags[0].key, "named_flag");
    CHECK(named_flags[0].value);
    const auto named_variables = session.State()->NamedVariables();
    REQUIRE_EQ(named_variables.size(), 1u);
    CHECK_EQ(named_variables[0].key, "named_var");
    CHECK_EQ(named_variables[0].value, 2);
    RenderFrameOutput frame = DrawSession(session, {});
    CHECK(HasLabel(frame, "stock.end"));
    CheckDialogueBand(frame);
}

} // namespace
