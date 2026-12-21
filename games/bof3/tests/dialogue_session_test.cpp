#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <bof3/ui_art.hpp>
#include <foundation/io/vfs.hpp>
#include <openbof3/sdk/host_bridge.hpp>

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
using namespace engine::sim;
using namespace engine::types;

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

std::string read_fixture() {
    const auto path = std::filesystem::path{__FILE__}.parent_path() / "fixtures" / "dialogue.toml";
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.good());
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

std::vector<byte> bytes_of(std::string_view text) {
    std::vector<byte> bytes(text.size());
    for (usize i = 0u; i < text.size(); ++i) bytes[i] = static_cast<byte>(static_cast<unsigned char>(text[i]));
    return bytes;
}

foundation::io::vfs make_library(std::vector<foundation::io::named_bytes> files) {
    foundation::io::vfs library;
    auto mount = foundation::io::make_memory_mount(std::move(files));
    REQUIRE_MESSAGE(mount.has_value(), "memory mount failed");
    (void)library.add(std::move(*mount));
    return library;
}

void require_ok(const std::expected<void, std::string>& result) {
    const std::string message = result ? std::string{} : result.error();
    REQUIRE_MESSAGE(result.has_value(), message);
}

void replace_all(std::string& text, std::string_view from, std::string_view to) {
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

    void add(std::string_view locale, std::string_view key, std::string_view text) {
        entries.push_back({std::string(locale), std::string(key), std::string(text)});
    }
};

std::string_view resolve_text(void* user, std::string_view key, std::string_view locale) noexcept {
    auto& texts = *static_cast<Texts*>(user);
    ++texts.calls;
    for (const auto& entry : texts.entries) {
        if (entry.locale == locale && entry.key == key) return entry.text;
    }
    return {};
}

void add_orchard_texts(Texts& texts) {
    texts.add("en", "mira", "Mira");
    texts.add("en", "orchard.arrival", kArrivalEn);
    texts.add("en", "orchard.ask", kAskEn);
    texts.add("en", "orchard.ask.v2", kAskV2En);
    texts.add("en", "orchard.choice.share", "Share an apple");
    texts.add("en", "orchard.choice.keep", "Keep the apple");
    texts.add("en", "orchard.choice.leave", "Leave");
    texts.add("en", "orchard.trusted", "Trusted.");
    texts.add("en", "orchard.farewell", "Farewell.");
    texts.add("en", "orchard.ending", "The End");
}

bool in_dialogue_band(u32 layer) noexcept {
    return layer >= DialogueSession::panel_layer && layer <= DialogueSession::cursor_layer;
}

bool has_label(const RenderFrameOutput& frame, std::string_view text) {
    return std::ranges::any_of(frame.labels,
                               [text](const RenderLabel& line) { return std::string_view(line.text) == text; });
}

std::vector<RenderImage> cursor_art() {
    std::vector<RenderImage> art(std::to_underlying(UiArt::Cursor) + 1u);
    auto& cursor = art[std::to_underlying(UiArt::Cursor)];
    cursor.width = 4u;
    cursor.height = 4u;
    cursor.rgba.assign(4u * 4u * 4u, byte{0xFF});
    return art;
}

RenderFrameOutput draw_session(const DialogueSession& session, std::span<const RenderImage> art) {
    RenderFrameOutput frame;
    frame.window_style = 0u;
    session.render(frame, art, 4.0f / 3.0f);
    return frame;
}

void check_dialogue_band(const RenderFrameOutput& frame) {
    CHECK(std::ranges::any_of(frame.quads, [](const RenderQuad2D& quad) { return in_dialogue_band(quad.layer); }));
    CHECK(std::ranges::any_of(frame.triangles,
                              [](const RenderTriangle& triangle) { return in_dialogue_band(triangle.layer); }));
    CHECK(std::ranges::any_of(frame.labels, [](const RenderLabel& line) { return in_dialogue_band(line.layer); }));
    for (const auto& quad : frame.quads) CHECK(in_dialogue_band(quad.layer));
    for (const auto& triangle : frame.triangles) CHECK(in_dialogue_band(triangle.layer));
    for (const auto& line : frame.labels) CHECK(in_dialogue_band(line.layer));
    for (const auto& image : frame.images) CHECK(in_dialogue_band(image.layer));
}

DialogueWrite flag_write(std::string_view key, bool value) {
    return {.key = key, .kind = DialogueValueKind::Flag, .flag = value};
}

DialogueWrite variable_write(std::string_view key, i64 value) {
    return {.value = value, .key = key, .kind = DialogueValueKind::Variable};
}

TEST_CASE("Dialogue session drives input, branches and renders in its own layer band") {
    const std::string orchard = read_fixture();
    std::string v2(orchard);
    replace_all(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    const auto library = make_library({
        {std::string(kOrchardPath), bytes_of(orchard)},
        {std::string(kV2Path), bytes_of(v2)},
        {std::string(kInvalidChoicePath), bytes_of(kInvalidChoiceStory)},
    });

    Texts texts;
    add_orchard_texts(texts);
    ScenarioState scene{.scenario_id = 1, .variables = {10, 20, 30, 40}};
    FlagStore flags;
    DialogueSession session(scene, flags, 700u, "en");
    session.set_text_resolver(resolve_text, &texts);
    REQUIRE(session.story_path().empty());

    require_ok(session.load(library, kOrchardPath));
    CHECK(session.loaded());
    CHECK_FALSE(session.presenting());
    CHECK(session.status() == DialogueStatus::Empty);
    REQUIRE(session.start());
    CHECK(session.presenting());
    CHECK_EQ(session.frame().node_id, "arrival");
    CHECK(session.frame().text_resolved);
    CHECK_EQ(session.frame().speaker, "Mira");
    CHECK_EQ(session.frame().text, kArrivalEn);

    const auto art = cursor_art();
    RenderFrameOutput frame = draw_session(session, art);
    check_dialogue_band(frame);
    CHECK(has_label(frame, "Mira"));
    CHECK(has_label(frame, "Mira: The gate is open."));
    CHECK(has_label(frame, "wait for harvest."));
    CHECK(std::ranges::any_of(frame.labels,
                              [](const RenderLabel& line) { return line.layer == DialogueSession::text_layer; }));
    CHECK(std::ranges::any_of(frame.triangles, [](const RenderTriangle& triangle) {
        return triangle.layer == DialogueSession::panel_layer;
    }));

    const usize resolver_calls = texts.calls;
    const DialogueCursor before_idle = session.cursor();
    CHECK_FALSE(session.tick(InputSnapshot{}));
    CHECK_FALSE(session.tick(InputSnapshot{.held_mask = HostInputConfirm}));
    CHECK_EQ(texts.calls, resolver_calls);
    CHECK(session.cursor() == before_idle);

    CHECK(session.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(session.bundle().page().page, 1u);
    frame = draw_session(session, art);
    CHECK(has_label(frame, "A second page."));
    CHECK_FALSE(has_label(frame, "Mira: The gate is open."));

    CHECK(session.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(session.frame().node_id, "ask");
    auto choices = session.bundle().choices();
    REQUIRE(choices.open);
    REQUIRE_EQ(choices.items.size(), 3u);
    CHECK_EQ(choices.selected, 0u);

    frame = draw_session(session, art);
    CHECK(has_label(frame, "What will you do?"));
    CHECK(has_label(frame, "Share an apple"));
    CHECK(has_label(frame, "Keep the apple"));
    CHECK(has_label(frame, "Leave"));
    CHECK(std::ranges::any_of(frame.images,
                              [](const RenderImage& image) { return image.layer == DialogueSession::cursor_layer; }));
    check_dialogue_band(frame);

    const DialogueWrite dismiss[] = {flag_write("dismissed", true)};
    REQUIRE(session.state()->commit(dismiss));
    REQUIRE(session.refresh());
    choices = session.bundle().choices();
    REQUIRE_EQ(choices.items.size(), 3u);
    CHECK(choices.items[2].state == DialogueChoiceState::Unavailable);

    CHECK(session.tick(InputSnapshot{.pressed_mask = HostInputDown}));
    CHECK_EQ(session.bundle().selected_choice(), "keep");
    CHECK(session.tick(InputSnapshot{.pressed_mask = HostInputDown}));
    CHECK_EQ(session.bundle().selected_choice(), "share");
    const DialogueCursor before_invalid = session.cursor();
    CHECK_FALSE(session.choose("leave"));
    CHECK_FALSE(session.choose("missing"));
    CHECK(session.cursor() == before_invalid);

    const DialogueWrite allow[] = {flag_write("dismissed", false)};
    REQUIRE(session.state()->commit(allow));
    REQUIRE(session.refresh());
    CHECK(session.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(session.frame().node_id, "trusted");
    CHECK_EQ(session.frame().text, "Trusted.");
    CHECK_EQ(scene.scenario_id, 2);
    CHECK_EQ(scene.variables, (std::vector<i32>{10, 20, 30, 40}));
    bool shared = false;
    REQUIRE(session.state()->read_flag("shared_apple", shared));
    CHECK(shared);
    bool blessed = false;
    REQUIRE(session.state()->read_flag("orchard_blessed", blessed));
    CHECK(blessed);
    i64 trust = 0;
    REQUIRE(session.state()->read_variable("trust", trust));
    CHECK_EQ(trust, 1);

    CHECK(session.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK(session.status() == DialogueStatus::Ended);
    CHECK_EQ(session.frame().ending_key, "orchard.ending");
    CHECK_EQ(session.frame().text, "The End");
    CHECK(session.presenting());
    frame = draw_session(session, art);
    CHECK(has_label(frame, "The End"));

    CHECK(session.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_FALSE(session.presenting());
    frame = draw_session(session, art);
    CHECK(frame.quads.empty());
    CHECK(frame.triangles.empty());
    CHECK(frame.labels.empty());
    CHECK(frame.images.empty());

    ScenarioState invalid_scene{.scenario_id = 1, .variables = {}};
    FlagStore invalid_flags;
    DialogueSession invalid(invalid_scene, invalid_flags, 700u, "en");
    require_ok(invalid.load(library, kInvalidChoicePath));
    REQUIRE(invalid.start());
    CHECK_EQ(invalid.frame().node_id, "pick");
    choices = invalid.bundle().choices();
    REQUIRE_EQ(choices.items.size(), 2u);
    CHECK(choices.items[0].state == DialogueChoiceState::Invalid);
    CHECK(choices.items[1].state == DialogueChoiceState::Available);
    CHECK_EQ(choices.selected, 1u);
    CHECK_FALSE(invalid.choose("missing"));
    CHECK(invalid.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK(invalid.status() == DialogueStatus::Ended);
    CHECK_EQ(invalid.frame().node_id, "done");
}

TEST_CASE("Dialogue session keeps two worlds independent and preserves story on failure") {
    const std::string orchard = read_fixture();
    std::string v2(orchard);
    replace_all(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    const auto library = make_library({
        {std::string(kOrchardPath), bytes_of(orchard)},
        {std::string(kV2Path), bytes_of(v2)},
        {std::string(kBrokenPath), bytes_of(kBrokenStory)},
    });

    Texts texts;
    add_orchard_texts(texts);
    ScenarioState scene_a{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore flags_a;
    DialogueSession a(scene_a, flags_a, 700u, "en");
    a.set_text_resolver(resolve_text, &texts);
    ScenarioState scene_b{.scenario_id = 1, .variables = {9, 8, 7, 6}};
    FlagStore flags_b;
    DialogueSession b(scene_b, flags_b, 700u, "en");
    b.set_text_resolver(resolve_text, &texts);

    require_ok(b.load(library));
    CHECK_FALSE(b.opted_in());
    CHECK_FALSE(b.loaded());
    CHECK_FALSE(b.presenting());
    CHECK_FALSE(b.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    RenderFrameOutput untouched = draw_session(b, {});
    CHECK(untouched.quads.empty());
    CHECK(untouched.triangles.empty());
    CHECK(untouched.labels.empty());
    CHECK(untouched.images.empty());
    CHECK_EQ(scene_b.scenario_id, 1);
    CHECK_EQ(scene_b.variables, (std::vector<i32>{9, 8, 7, 6}));
    CHECK(flags_b.words.empty());

    auto failed = b.load(library, "narratives/missing.toml");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().starts_with("narratives/missing.toml: "));
    CHECK_FALSE(b.loaded());
    CHECK_FALSE(b.opted_in());
    CHECK_FALSE(b.presenting());
    failed = b.load(library, kBrokenPath);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().starts_with(std::string(kBrokenPath) + ": "));
    CHECK(failed.error().find("dialogue:") != std::string::npos);
    CHECK_FALSE(b.loaded());
    CHECK_FALSE(b.opted_in());
    CHECK_EQ(scene_b.scenario_id, 1);
    CHECK(flags_b.words.empty());

    require_ok(a.load(library, kOrchardPath));
    REQUIRE(a.start());
    REQUIRE(a.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    REQUIRE(a.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(a.frame().node_id, "ask");
    const DialogueWrite named[] = {flag_write("dismissed", true), variable_write("trust", 5)};
    REQUIRE(a.state()->commit(named));
    REQUIRE(a.refresh());
    const DialogueCursor saved_cursor = a.cursor();

    failed = a.reload(library, kBrokenPath);
    REQUIRE_FALSE(failed.has_value());
    CHECK(a.loaded());
    CHECK(a.presenting());
    CHECK(a.cursor() == saved_cursor);
    CHECK_EQ(a.story_path(), std::string_view(kOrchardPath));
    require_ok(a.reload(library));
    CHECK(a.loaded());
    CHECK(a.presenting());
    CHECK(a.cursor() == saved_cursor);
    CHECK_EQ(a.frame().node_id, "ask");
    CHECK_EQ(a.frame().text_key, "orchard.ask");
    bool dismissed = false;
    i64 trust = 0;
    REQUIRE(a.state()->read_flag("dismissed", dismissed));
    CHECK(dismissed);
    REQUIRE(a.state()->read_variable("trust", trust));
    CHECK_EQ(trust, 5);
    RenderFrameOutput still_drawn = draw_session(a, {});
    CHECK(has_label(still_drawn, "What will you do?"));

    require_ok(a.reload(library, kV2Path));
    CHECK(a.loaded());
    CHECK(a.cursor() == saved_cursor);
    CHECK_EQ(a.frame().node_id, "ask");
    CHECK_EQ(a.frame().text_key, "orchard.ask.v2");
    CHECK_EQ(a.frame().text, kAskV2En);
    REQUIRE(a.state()->read_flag("dismissed", dismissed));
    CHECK(dismissed);
    REQUIRE(a.state()->read_variable("trust", trust));
    CHECK_EQ(trust, 5);

    require_ok(a.load(library, ""));
    CHECK(a.loaded());
    CHECK(a.cursor() == saved_cursor);
    CHECK_EQ(a.frame().text_key, "orchard.ask.v2");

    REQUIRE(a.choose("share"));
    CHECK_EQ(a.frame().node_id, "trusted");
    CHECK_EQ(scene_a.scenario_id, 2);
    REQUIRE(a.state()->read_variable("trust", trust));
    CHECK_EQ(trust, 6);
    bool shared = false;
    REQUIRE(a.state()->read_flag("shared_apple", shared));
    CHECK(shared);
    bool blessed = false;
    REQUIRE(a.state()->read_flag("orchard_blessed", blessed));
    CHECK(blessed);

    REQUIRE(a.resume(saved_cursor));
    CHECK(a.presenting());
    CHECK(a.cursor() == saved_cursor);
    CHECK_EQ(a.frame().node_id, "ask");
    CHECK_EQ(a.frame().text_key, "orchard.ask.v2");
    const DialogueCursor before_bad = a.cursor();
    CHECK_FALSE(a.resume(DialogueCursor{.story = "other", .node = "ask", .status = DialogueStatus::Active}));
    CHECK_FALSE(a.resume(DialogueCursor{.story = "orchard_gate", .node = "missing", .status = DialogueStatus::Active}));
    CHECK(a.cursor() == before_bad);
    CHECK_EQ(a.frame().node_id, "ask");

    require_ok(b.load(library, kOrchardPath));
    REQUIRE(b.start());
    REQUIRE(b.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    REQUIRE(b.tick(InputSnapshot{.pressed_mask = HostInputConfirm}));
    CHECK_EQ(b.frame().node_id, "ask");
    REQUIRE(b.choose("keep"));
    CHECK_EQ(b.frame().node_id, "farewell");
    CHECK_EQ(b.frame().text, "Farewell.");
    CHECK_EQ(scene_b.scenario_id, 1);
    CHECK_EQ(scene_b.variables, (std::vector<i32>{9, 8, 7, 6}));
    CHECK_EQ(scene_a.variables, (std::vector<i32>{1, 2, 3, 4}));
    bool kept = false;
    REQUIRE(b.state()->read_flag("kept_apple", kept));
    CHECK(kept);
    bool b_shared = true;
    REQUIRE(b.state()->read_flag("shared_apple", b_shared));
    CHECK_FALSE(b_shared);
    i64 b_trust = 0;
    REQUIRE(b.state()->read_variable("trust", b_trust));
    CHECK_EQ(b_trust, -1);
    bool a_kept = true;
    REQUIRE(a.state()->read_flag("kept_apple", a_kept));
    CHECK_FALSE(a_kept);
    bool a_dismissed = false;
    REQUIRE(a.state()->read_flag("dismissed", a_dismissed));
    CHECK(a_dismissed);
    bool b_dismissed = true;
    REQUIRE(b.state()->read_flag("dismissed", b_dismissed));
    CHECK_FALSE(b_dismissed);
}

TEST_CASE("Dialogue session binds stock flags, variables and chapter to the authoritative world") {
    const auto library = make_library({{std::string(kStockPath), bytes_of(kStockStory)}});
    ScenarioState scene{.scenario_id = 1, .variables = {10, 20, 30}};
    FlagStore flags;
    DialogueSession session(scene, flags, 700u, "en");
    require_ok(session.load(library, kStockPath));
    REQUIRE(session.start());
    CHECK_EQ(session.frame().node_id, "line");
    REQUIRE(session.advance());
    CHECK_EQ(session.frame().node_id, "pick");
    REQUIRE(session.choose("commit"));
    CHECK(session.status() == DialogueStatus::Ended);
    CHECK_EQ(session.frame().node_id, "done");
    CHECK(flags.test(600u));
    CHECK_FALSE(flags.test(601u));
    CHECK_EQ(scene.variables[2], 35);
    CHECK_EQ(scene.scenario_id, 7);
    const auto named_flags = session.state()->named_flags();
    REQUIRE_EQ(named_flags.size(), 1u);
    CHECK_EQ(named_flags[0].key, "named_flag");
    CHECK(named_flags[0].value);
    const auto named_variables = session.state()->named_variables();
    REQUIRE_EQ(named_variables.size(), 1u);
    CHECK_EQ(named_variables[0].key, "named_var");
    CHECK_EQ(named_variables[0].value, 2);
    RenderFrameOutput frame = draw_session(session, {});
    CHECK(has_label(frame, "stock.end"));
    check_dialogue_band(frame);
}

} // namespace
