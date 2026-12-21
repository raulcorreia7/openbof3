#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>
#include <foundation/io/vfs.hpp>

#include "sys/dialogue/dialogue_bundle.hpp"
#include "sys/flags.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;

constexpr std::string_view kOrchardPath = "narratives/orchard.toml";
constexpr std::string_view kDecoyStory = R"toml(
version = 1
id = "decoy"
initial = "line"

[[nodes]]
id = "line"
kind = "line"
text = "decoy.text"
next = "done"

[[nodes]]
id = "done"
kind = "end"
ending = "decoy.end"
)toml";
constexpr std::string_view kBrokenStory = "version = 2\nid = \"bad\"\ninitial = \"x\"\nnodes = []\n";

constexpr std::string_view kArrivalEn = "Mira: The gate is open.\nBeyond it: apples\nwait for harvest.\fA second page.";
constexpr std::string_view kArrivalPage0En = "Mira: The gate is open.\nBeyond it: apples";
constexpr std::string_view kArrivalJa = "門が開いている。\nりんごが待つ。\f二ページ目。";
constexpr std::string_view kAskEn = "What will you do?\nThink.\nEnd.";
constexpr std::string_view kAskJa = "どうする？\n選ぶ。\f終わり。";
constexpr std::string_view kAskV2En = "What now?\nDecide.";
constexpr std::string_view kShareEn = "Share an apple";
constexpr std::string_view kKeepEn = "Keep the apple";
constexpr std::string_view kLeaveEn = "Leave";
constexpr std::string_view kShareJa = "りんごを分ける";

std::string read_fixture() {
    const auto path = std::filesystem::path{__FILE__}.parent_path() / "fixtures" / "dialogue.toml";
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.good());
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

struct TextEntry {
    std::string locale;
    std::string key;
    std::string text;
};

struct Texts {
    std::vector<TextEntry> entries;

    void add(std::string_view locale, std::string_view key, std::string_view text) {
        entries.push_back({std::string(locale), std::string(key), std::string(text)});
    }
};

std::string_view resolve_text(void* user, std::string_view key, std::string_view locale) noexcept {
    const auto& texts = *static_cast<const Texts*>(user);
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
    texts.add("en", "orchard.choice.share", kShareEn);
    texts.add("en", "orchard.choice.keep", kKeepEn);
    texts.add("en", "orchard.choice.leave", kLeaveEn);
    texts.add("en", "orchard.trusted", "Trusted.");
    texts.add("en", "orchard.farewell", "Farewell.");
    texts.add("en", "orchard.ending", "The End");

    texts.add("ja", "mira", "ミラ");
    texts.add("ja", "orchard.arrival", kArrivalJa);
    texts.add("ja", "orchard.ask", kAskJa);
    texts.add("ja", "orchard.choice.share", kShareJa);
    texts.add("ja", "orchard.choice.keep", "りんごを取っておく");
    texts.add("ja", "orchard.choice.leave", "立ち去る");
    texts.add("ja", "orchard.trusted", "信頼。");
    texts.add("ja", "orchard.farewell", "さようなら。");
    texts.add("ja", "orchard.ending", "終わり");
}

std::vector<byte> bytes_of(std::string_view text) {
    std::vector<byte> bytes(text.size());
    for (usize i = 0; i < text.size(); ++i) bytes[i] = static_cast<byte>(static_cast<unsigned char>(text[i]));
    return bytes;
}

std::shared_ptr<const foundation::io::mount> memory_mount(std::vector<foundation::io::named_bytes> files) {
    auto made = foundation::io::make_memory_mount(std::move(files));
    REQUIRE_MESSAGE(made.has_value(), "memory mount failed");
    return *made;
}

foundation::io::vfs make_library(std::vector<foundation::io::named_bytes> files) {
    foundation::io::vfs library;
    auto mount = memory_mount(std::move(files));
    (void)library.add(std::move(mount));
    return library;
}

void require_ok(const std::expected<void, std::string>& result) {
    const std::string message = result ? std::string{} : result.error();
    REQUIRE_MESSAGE(result.has_value(), message);
}

void replace_all(std::string& text, std::string_view from, std::string_view to) {
    usize position = 0;
    while ((position = text.find(from.data(), position, from.size())) != std::string::npos) {
        text.replace(position, from.size(), to.data(), to.size());
        position += to.size();
    }
}

DialogueWrite flag_write(std::string_view key, bool value) {
    return {.key = key, .kind = DialogueValueKind::Flag, .flag = value};
}

DialogueWrite variable_write(std::string_view key, i64 value) {
    return {.value = value, .key = key, .kind = DialogueValueKind::Variable};
}

struct LiveState {
    ScenarioState scenario;
    std::vector<u64> words;
    std::vector<i32> script_vars;
    std::vector<DialogueState::NamedFlag> named_flags;
    std::vector<DialogueState::NamedVariable> named_variables;
};

LiveState capture_live(const ScenarioState& scenario, const FlagStore& flags, const DialogueState& state) {
    const auto named_flags = state.named_flags();
    const auto named_variables = state.named_variables();
    return {
        .scenario = scenario,
        .words = flags.words,
        .script_vars = flags.script_vars,
        .named_flags = std::vector<DialogueState::NamedFlag>(named_flags.begin(), named_flags.end()),
        .named_variables = std::vector<DialogueState::NamedVariable>(named_variables.begin(), named_variables.end()),
    };
}

bool same_live(const LiveState& lhs, const LiveState& rhs) {
    return lhs.scenario == rhs.scenario && lhs.words == rhs.words && lhs.script_vars == rhs.script_vars &&
           lhs.named_flags == rhs.named_flags && lhs.named_variables == rhs.named_variables;
}

void fill_scenario(ScenarioState& scenario) {
    scenario.scenario_id = 1;
    scenario.flags = 0xDEADBEEFu;
    scenario.mode = 7u;
    scenario.staged_actor_slot = 3u;
    scenario.step = -12;
    scenario.sub_step = 99u;
    scenario.timer = 123456u;
    scenario.last_encounter_steps = 555u;
    scenario.variables = {11, 22, 33, 44, 55};
}

void fill_flags(FlagStore& flags) {
    flags.words = {0x8000000000000001ULL, 0u, 0u, 0xFFFF'FFFF'FFFF'FFFFULL};
    flags.script_vars = {111, -222, 333};
}

StoryArchive rebuild_archive(std::span<const byte> payload) {
    StoryArchive archive;
    archive.reserve(story_save_header_size + payload.size());
    foundation::base::append_le<u32>(archive, story_save_magic);
    foundation::base::append_le<u32>(archive, story_save_version);
    foundation::base::append_le<u64>(archive, static_cast<u64>(payload.size()));
    foundation::base::append_le<u32>(archive, foundation::base::crc32(payload));
    archive.insert(archive.end(), payload.begin(), payload.end());
    return archive;
}

bool replace_ascii(std::vector<byte>& bytes, std::string_view from, std::string_view to) {
    if (from.size() != to.size()) return false;
    for (usize offset = 0; offset + from.size() <= bytes.size(); ++offset) {
        bool match = true;
        for (usize i = 0; i < from.size(); ++i) {
            if (bytes[offset + i] != static_cast<byte>(static_cast<unsigned char>(from[i]))) {
                match = false;
                break;
            }
        }
        if (!match) continue;
        for (usize i = 0; i < to.size(); ++i) {
            bytes[offset + i] = static_cast<byte>(static_cast<unsigned char>(to[i]));
        }
        return true;
    }
    return false;
}

struct OrchardWorld {
    std::string fixture;
    Texts texts;
    foundation::io::vfs library;
    ScenarioState scene;
    FlagStore flags;
    DialogueBundle bundle;

    OrchardWorld()
        : fixture(read_fixture()),
          library(
              make_library({{std::string(kOrchardPath), bytes_of(fixture)}, {"orchard.toml", bytes_of(kDecoyStory)}})),
          bundle(scene, flags, 700u, "en") {
        scene.scenario_id = 1;
        scene.variables = {10, 20, 30, 40};
        add_orchard_texts(texts);
        bundle.set_text_resolver(resolve_text, &texts);
        bundle.menu().lines_per_page = 2;
        bundle.menu().choices_per_page = 2;
    }
};

TEST_CASE("Dialogue bundle loads, pages, navigates guards and commits choices") {
    OrchardWorld world;
    auto& bundle = world.bundle;
    require_ok(bundle.load(world.library, kOrchardPath));
    CHECK(bundle.loaded());
    REQUIRE(bundle.story() != nullptr);
    CHECK_EQ(bundle.story()->id, "orchard_gate");
    CHECK(bundle.valid());
    CHECK(bundle.diagnostics().empty());
    CHECK(bundle.status() == DialogueStatus::Empty);
    REQUIRE(bundle.start());
    CHECK_EQ(bundle.frame().node_id, "arrival");
    CHECK(bundle.frame().text_resolved);
    CHECK(bundle.frame().speaker_resolved);
    CHECK_EQ(bundle.frame().speaker, "Mira");
    CHECK_EQ(bundle.frame().text, kArrivalEn);

    auto page = bundle.page();
    CHECK_EQ(page.pages, 3u);
    CHECK_EQ(page.page, 0u);
    CHECK(page.first);
    CHECK_FALSE(page.last);
    CHECK_EQ(page.text, kArrivalPage0En);
    auto step = bundle.menu_step({.confirm = true});
    CHECK(step.mode == DialogueMenu::Mode::Text);
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(step.moved);
    CHECK_EQ(bundle.page().text, "wait for harvest.");
    step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK_EQ(bundle.page().text, "A second page.");
    CHECK(bundle.page().last);
    step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Advance);
    REQUIRE(bundle.advance());
    CHECK_EQ(bundle.frame().node_id, "ask");
    CHECK_EQ(bundle.frame().text, kAskEn);

    auto view = bundle.choices();
    CHECK_FALSE(view.open);
    CHECK(view.has_available);
    CHECK_EQ(view.selected, 0u);
    CHECK_EQ(view.pages, 2u);
    REQUIRE_EQ(view.items.size(), 2u);
    CHECK_EQ(view.items[0].id, "share");
    CHECK(view.items[0].resolved);
    CHECK_EQ(view.items[0].text, kShareEn);
    CHECK_EQ(view.items[1].id, "keep");

    step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.choices().open);
    step = bundle.menu_step({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.selected_choice(), "keep");
    step = bundle.menu_step({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.selected_choice(), "leave");
    view = bundle.choices();
    CHECK_EQ(view.selected, 2u);
    CHECK_EQ(view.first, 2u);
    CHECK_EQ(view.page, 1u);
    REQUIRE_EQ(view.items.size(), 1u);
    CHECK_EQ(view.items[0].id, "leave");
    step = bundle.menu_step({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.selected_choice(), "share");

    const DialogueCursor before_cancel = bundle.cursor();
    step = bundle.menu_step({.confirm = true, .cancel = true});
    CHECK(step.action == DialogueMenu::Action::Cancel);
    CHECK(bundle.cursor() == before_cancel);
    bool shared = true;
    REQUIRE(bundle.state()->read_flag("shared_apple", shared));
    CHECK_FALSE(shared);

    const DialogueWrite dismiss[] = {flag_write("dismissed", true)};
    REQUIRE(bundle.state()->commit(dismiss));
    REQUIRE(bundle.refresh());
    step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.choices().open);
    CHECK_EQ(bundle.selected_choice(), "share");
    step = bundle.menu_step({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.selected_choice(), "keep");
    step = bundle.menu_step({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.selected_choice(), "share");
    step = bundle.menu_step({.up = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.selected_choice(), "keep");
    CHECK(bundle.frame().choices[2].state == DialogueChoiceState::Unavailable);
    const DialogueWrite allow[] = {flag_write("dismissed", false)};
    REQUIRE(bundle.state()->commit(allow));
    REQUIRE(bundle.refresh());
    CHECK(bundle.frame().choices[2].state == DialogueChoiceState::Available);
    CHECK_EQ(bundle.selected_choice(), "keep");

    REQUIRE(bundle.choose("keep"));
    CHECK_EQ(bundle.frame().node_id, "farewell");
    CHECK_EQ(bundle.frame().text, "Farewell.");
    CHECK_FALSE(bundle.frame().speaker_resolved);
    i64 trust = 0;
    REQUIRE(bundle.state()->read_variable("trust", trust));
    CHECK_EQ(trust, -1);
    bool kept = false;
    REQUIRE(bundle.state()->read_flag("kept_apple", kept));
    CHECK(kept);
    bool blessed = true;
    REQUIRE(bundle.state()->read_flag("orchard_blessed", blessed));
    CHECK_FALSE(blessed);
    CHECK_EQ(world.scene.scenario_id, 1);
    CHECK_EQ(world.scene.variables, (std::vector<i32>{10, 20, 30, 40}));
    CHECK(world.flags.words.empty());
    REQUIRE(bundle.advance());
    CHECK(bundle.status() == DialogueStatus::Ended);
    CHECK_EQ(bundle.frame().ending_key, "orchard.ending");
    CHECK_EQ(bundle.frame().text, "The End");
    CHECK(DialogueMenu::mode(bundle.frame()) == DialogueMenu::Mode::Ended);
    CHECK(bundle.menu_step({.confirm = true}).action == DialogueMenu::Action::Close);
}

TEST_CASE("Dialogue bundle load resets named state while reload preserves it") {
    constexpr std::string_view second = R"toml(
version = 1
id = "second"
initial = "start"

[[nodes]]
id = "start"
kind = "line"
text = "second.start"
next = "pick"

[[nodes]]
id = "pick"
kind = "choice"
prompt = "second.pick"

[[nodes.choices]]
id = "guarded"
text = "second.guarded"
next = "end"
conditions = [{ flag = "shared_apple", value = true }]

[[nodes.choices]]
id = "fallback"
text = "second.fallback"
next = "end"
effects = [{ flag = "kept_b", op = "set" }]

[[nodes]]
id = "end"
kind = "end"
ending = "second.end"
)toml";

    ScenarioState scene{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore flags;
    DialogueBundle bundle(scene, flags, 700u, "en");
    require_ok(bundle.load_source(read_fixture()));
    REQUIRE(bundle.start());
    REQUIRE(bundle.advance());
    REQUIRE(bundle.choose("share"));
    bool shared = false;
    i64 trust = 0;
    REQUIRE(bundle.state()->read_flag("shared_apple", shared));
    CHECK(shared);
    REQUIRE(bundle.state()->read_variable("trust", trust));
    CHECK_EQ(trust, 1);

    require_ok(bundle.load_source(second));
    CHECK(bundle.status() == DialogueStatus::Empty);
    REQUIRE(bundle.state()->read_flag("shared_apple", shared));
    CHECK_FALSE(shared);
    CHECK_FALSE(bundle.state()->read_flag("trust", shared));
    CHECK_FALSE(bundle.state()->read_variable("trust", trust));

    REQUIRE(bundle.start());
    REQUIRE(bundle.advance());
    bool saw_guarded = false;
    for (const auto& choice : bundle.frame().choices) {
        if (choice.id == "guarded") {
            saw_guarded = true;
            CHECK(choice.state == DialogueChoiceState::Unavailable);
        }
    }
    CHECK(saw_guarded);
    CHECK(bundle.selected_choice() == "fallback");

    const auto archive = bundle.save();
    REQUIRE(archive.has_value());
    ScenarioState fresh_scene;
    FlagStore fresh_flags;
    DialogueBundle fresh(fresh_scene, fresh_flags, 700u, "en");
    require_ok(fresh.load_source(second));
    CHECK(fresh.restore(*archive) == StorySaveError::None);
    CHECK(fresh.status() == DialogueStatus::Active);
    CHECK_EQ(fresh.frame().node_id, "pick");
    CHECK(fresh.cursor() == bundle.cursor());

    REQUIRE(bundle.choose("fallback"));
    CHECK(bundle.status() == DialogueStatus::Ended);
    bool kept = false;
    REQUIRE(bundle.state()->read_flag("kept_b", kept));
    CHECK(kept);
    require_ok(bundle.reload_source(second));
    CHECK(bundle.status() == DialogueStatus::Ended);
    CHECK_EQ(bundle.frame().node_id, "end");
    REQUIRE(bundle.state()->read_flag("kept_b", kept));
    CHECK(kept);
}

TEST_CASE("Dialogue bundle load and reload keep live state intact on failure") {
    const std::string orchard = read_fixture();
    std::string v2(orchard);
    replace_all(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    std::string missing_ask(orchard);
    replace_all(missing_ask, "\"ask\"", "\"ask_gone\"");
    const auto library = make_library({
        {std::string(kOrchardPath), bytes_of(orchard)},
        {"orchard.toml", bytes_of(kDecoyStory)},
        {"broken.toml", bytes_of(kBrokenStory)},
        {"narratives/v2.toml", bytes_of(v2)},
        {"narratives/gone.toml", bytes_of(missing_ask)},
        {"narratives/broken.toml", bytes_of(kBrokenStory)},
    });

    ScenarioState scene{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore flags;
    DialogueBundle bundle(scene, flags, 700u, "en");
    const auto idle_save = bundle.save();
    REQUIRE_FALSE(idle_save.has_value());
    CHECK(idle_save.error() == StorySaveError::InvalidState);
    CHECK_FALSE(bundle.refresh());

    auto result = bundle.load(library, "missing.toml");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().starts_with("missing.toml: "));
    CHECK(result.error().find("not found") != std::string::npos);
    CHECK_FALSE(bundle.loaded());

    result = bundle.load(library, kOrchardPath, 32u);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().starts_with("narratives/orchard.toml: "));
    CHECK(result.error().find("too large") != std::string::npos);
    CHECK_FALSE(bundle.loaded());

    result = bundle.load(library, "broken.toml");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().starts_with("broken.toml: "));
    CHECK(result.error().find("dialogue:") != std::string::npos);
    CHECK_FALSE(bundle.loaded());

    require_ok(bundle.load(library, "orchard.toml"));
    REQUIRE(bundle.story() != nullptr);
    CHECK_EQ(bundle.story()->id, "decoy");
    require_ok(bundle.load(library, kOrchardPath));
    REQUIRE(bundle.story() != nullptr);
    CHECK_EQ(bundle.story()->id, "orchard_gate");
    result = bundle.load(library, "broken.toml");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(bundle.story() != nullptr);
    CHECK_EQ(bundle.story()->id, "orchard_gate");

    Texts texts;
    add_orchard_texts(texts);
    bundle.set_text_resolver(resolve_text, &texts);
    bundle.menu().lines_per_page = 2;
    REQUIRE(bundle.start());
    REQUIRE(bundle.advance());
    REQUIRE(bundle.state()->register_flag("extra_flag"));
    REQUIRE(bundle.state()->register_variable("extra_var"));
    const DialogueWrite named[] = {
        flag_write("dismissed", true),
        flag_write("extra_flag", true),
        variable_write("extra_var", -77),
        variable_write("trust", 5),
    };
    REQUIRE(bundle.state()->commit(named));
    auto step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK_EQ(bundle.page().page, 1u);
    const DialogueCursor active_cursor = bundle.cursor();

    require_ok(bundle.reload(library, "narratives/v2.toml"));
    CHECK_EQ(bundle.story()->id, "orchard_gate");
    CHECK(bundle.cursor() == active_cursor);
    CHECK_EQ(bundle.frame().node_id, "ask");
    CHECK_EQ(bundle.frame().text_key, "orchard.ask.v2");
    CHECK(bundle.frame().text_resolved);
    CHECK_EQ(bundle.frame().text, kAskV2En);
    CHECK_EQ(bundle.page().page, 0u);
    bool flag = false;
    i64 value = 0;
    REQUIRE(bundle.state()->read_flag("extra_flag", flag));
    CHECK(flag);
    REQUIRE(bundle.state()->read_variable("extra_var", value));
    CHECK_EQ(value, -77);
    REQUIRE(bundle.state()->read_variable("trust", value));
    CHECK_EQ(value, 5);

    const DialogueCursor before_fail = bundle.cursor();
    auto failed = bundle.reload(library, "narratives/broken.toml");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().starts_with("narratives/broken.toml: "));
    CHECK(failed.error().find("dialogue:") != std::string::npos);
    CHECK(bundle.cursor() == before_fail);
    CHECK_EQ(bundle.frame().text_key, "orchard.ask.v2");

    failed = bundle.reload(library, "narratives/gone.toml");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().find("cursor cannot resume") != std::string::npos);
    CHECK(bundle.cursor() == before_fail);
    CHECK_EQ(bundle.frame().text_key, "orchard.ask.v2");

    failed = bundle.reload(library, "narratives/v2.toml", 16u);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().find("too large") != std::string::npos);
    CHECK_EQ(bundle.frame().text_key, "orchard.ask.v2");

    const DialogueCursor trusted_cursor{.story = "orchard_gate", .node = "trusted", .status = DialogueStatus::Active};
    require_ok(bundle.reload(library, "narratives/v2.toml", DialogueBundle::max_source_bytes, &trusted_cursor));
    CHECK_EQ(bundle.frame().node_id, "trusted");
    CHECK_EQ(bundle.frame().text, "Trusted.");
    CHECK(bundle.cursor() == trusted_cursor);
    const DialogueCursor bad_cursor{.story = "orchard_gate", .node = "nowhere", .status = DialogueStatus::Active};
    failed = bundle.reload(library, "narratives/v2.toml", DialogueBundle::max_source_bytes, &bad_cursor);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().find("cursor cannot resume") != std::string::npos);
    CHECK(bundle.cursor() == trusted_cursor);
    CHECK_EQ(bundle.frame().node_id, "trusted");

    CHECK_FALSE(bundle.resume(DialogueCursor{.story = "other", .node = "ask", .status = DialogueStatus::Active}));
    CHECK_FALSE(
        bundle.resume(DialogueCursor{.story = "orchard_gate", .node = "missing", .status = DialogueStatus::Active}));
    CHECK_FALSE(
        bundle.resume(DialogueCursor{.story = "orchard_gate", .node = "done", .status = DialogueStatus::Active}));
    CHECK_FALSE(
        bundle.resume(DialogueCursor{.story = "orchard_gate", .node = "trusted", .status = DialogueStatus::Ended}));
    CHECK_FALSE(bundle.resume(DialogueCursor{.story = "orchard_gate",
                                             .node = "trusted",
                                             .status = DialogueStatus::Blocked,
                                             .blocked = DialogueBlock::None}));
    CHECK_FALSE(bundle.resume(DialogueCursor{}));
    CHECK(bundle.cursor() == trusted_cursor);
    CHECK(bundle.resume(before_fail));
    CHECK(bundle.cursor() == active_cursor);
    CHECK_EQ(bundle.frame().text_key, "orchard.ask.v2");

    ScenarioState fresh_scene;
    FlagStore fresh_flags;
    DialogueBundle fresh(fresh_scene, fresh_flags, 700u, "en");
    fresh.set_text_resolver(resolve_text, &texts);
    require_ok(fresh.load(library, kOrchardPath));
    require_ok(fresh.reload(library, "narratives/v2.toml"));
    CHECK(fresh.status() == DialogueStatus::Empty);
    REQUIRE(fresh.start());
    REQUIRE(fresh.advance());
    CHECK_EQ(fresh.frame().text_key, "orchard.ask.v2");
}

TEST_CASE("Dialogue bundle switches locale, falls back to keys and survives moves") {
    const std::string orchard = read_fixture();
    std::string v2(orchard);
    replace_all(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    const auto library =
        make_library({{std::string(kOrchardPath), bytes_of(orchard)}, {"narratives/v2.toml", bytes_of(v2)}});
    Texts texts;
    add_orchard_texts(texts);
    ScenarioState scene{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore flags;
    DialogueBundle bundle(scene, flags, 700u, "en");
    bundle.set_text_resolver(resolve_text, &texts);
    bundle.menu().lines_per_page = 2;
    require_ok(bundle.load(library, kOrchardPath));
    REQUIRE(bundle.start());
    CHECK_EQ(bundle.frame().speaker, "Mira");
    CHECK_EQ(bundle.frame().text, kArrivalEn);
    REQUIRE(bundle.set_locale("ja"));
    CHECK_EQ(bundle.frame().node_id, "arrival");
    CHECK(bundle.frame().text_resolved);
    CHECK_EQ(bundle.frame().speaker, "ミラ");
    CHECK_EQ(bundle.frame().text, kArrivalJa);
    CHECK_NE(bundle.page().text, kArrivalJa);
    auto step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.page().last);
    step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Advance);
    REQUIRE(bundle.advance());
    CHECK_EQ(bundle.frame().text, kAskJa);
    REQUIRE(bundle.set_locale("en"));
    CHECK_EQ(bundle.frame().node_id, "ask");
    CHECK_EQ(bundle.frame().text, kAskEn);
    step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.choices().open);
    REQUIRE(bundle.set_locale("ja"));
    CHECK_EQ(bundle.frame().text, kAskJa);
    step = bundle.menu_step({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    const auto view = bundle.choices();
    CHECK(view.open);
    CHECK(view.has_available);
    REQUIRE(view.items.size() >= 1u);
    CHECK(view.items[0].resolved);
    CHECK_EQ(view.items[0].text_key, "orchard.choice.share");
    CHECK_EQ(view.items[0].text, kShareJa);

    ScenarioState bare_scene;
    FlagStore bare_flags;
    DialogueBundle bare(bare_scene, bare_flags, 100u, "en");
    bare.set_text_resolver(resolve_text, &texts);
    constexpr std::string_view bare_story = R"toml(
version = 1
id = "bare"
initial = "start"

[[nodes]]
id = "start"
kind = "line"
speaker = "nobody"
text = "bare.missing"
next = "end"

[[nodes]]
id = "end"
kind = "end"
ending = "bare.ending"
)toml";
    require_ok(bare.load_source(bare_story));
    REQUIRE(bare.start());
    CHECK_EQ(bare.frame().text, "bare.missing");
    CHECK_FALSE(bare.frame().text_resolved);
    CHECK_EQ(bare.frame().speaker, "nobody");
    CHECK_FALSE(bare.frame().speaker_resolved);
    REQUIRE(bare.advance());
    CHECK(bare.status() == DialogueStatus::Ended);
    CHECK_EQ(bare.frame().ending_key, "bare.ending");
    CHECK_EQ(bare.frame().text, "bare.ending");
    CHECK_FALSE(bare.frame().text_resolved);

    ScenarioState move_scene{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore move_flags;
    DialogueBundle moving(move_scene, move_flags, 700u, "en");
    moving.set_text_resolver(resolve_text, &texts);
    require_ok(moving.load(library, "narratives/v2.toml"));
    REQUIRE(moving.start());
    REQUIRE(moving.advance());
    const DialogueWrite named[] = {variable_write("trust", 5)};
    REQUIRE(moving.state()->commit(named));
    DialogueBundle moved = std::move(moving);
    CHECK(moved.loaded());
    CHECK_EQ(moved.frame().node_id, "ask");
    CHECK_EQ(moved.frame().text, kAskV2En);
    ScenarioState target_scene;
    FlagStore target_flags;
    DialogueBundle target(target_scene, target_flags, 700u, "en");
    target.set_text_resolver(resolve_text, &texts);
    target = std::move(moved);
    CHECK_EQ(target.frame().node_id, "ask");
    CHECK_EQ(target.frame().text, kAskV2En);
    REQUIRE(target.choose("keep"));
    CHECK_EQ(target.frame().node_id, "trusted");
    CHECK_EQ(target.frame().text, "Trusted.");
    i64 value = 0;
    REQUIRE(target.state()->read_variable("trust", value));
    CHECK_EQ(value, 4);
    bool blessed = false;
    REQUIRE(target.state()->read_flag("orchard_blessed", blessed));
    CHECK(blessed);
    CHECK_EQ(move_scene.scenario_id, 2);
}

struct SavedFixture {
    std::string orchard;
    Texts texts;
    foundation::io::vfs library;
    ScenarioState scenario_a;
    FlagStore flags_a;
    DialogueBundle bundle_a;
    ScenarioState scenario_b;
    FlagStore flags_b;
    DialogueBundle bundle_b;
    StoryArchive archive;
    DialogueCursor saved_cursor;
    StorySaveState decoded;

    SavedFixture()
        : orchard(read_fixture()), library(make_library({{std::string(kOrchardPath), bytes_of(orchard)}})),
          bundle_a(scenario_a, flags_a, 700u, "en"), bundle_b(scenario_b, flags_b, 700u, "ja") {
        add_orchard_texts(texts);
        fill_scenario(scenario_a);
        fill_flags(flags_a);
        bundle_a.set_text_resolver(resolve_text, &texts);
        require_ok(bundle_a.load(library, kOrchardPath));
        REQUIRE(bundle_a.start());
        REQUIRE(bundle_a.advance());
        REQUIRE(bundle_a.state()->register_flag("legacy_gate"));
        REQUIRE(bundle_a.state()->register_variable("legacy_wide"));
        const DialogueWrite initial_a[] = {
            flag_write("legacy_gate", true),
            variable_write("legacy_wide", std::numeric_limits<i64>::min()),
            variable_write("trust", 3),
        };
        REQUIRE(bundle_a.state()->commit(initial_a));
        saved_cursor = bundle_a.cursor();
        auto result = bundle_a.save();
        REQUIRE(result.has_value());
        archive = std::move(*result);
        auto parsed = decode_story_state(archive);
        REQUIRE(parsed.has_value());
        decoded = *parsed;

        scenario_b.scenario_id = 42;
        scenario_b.flags = 7u;
        scenario_b.mode = 9u;
        scenario_b.variables = {9, 8};
        flags_b.words = {0x1234ULL};
        flags_b.script_vars = {777, -888};
        bundle_b.set_text_resolver(resolve_text, &texts);
        require_ok(bundle_b.load(library, kOrchardPath));
        REQUIRE(bundle_b.state()->register_flag("legacy_gate"));
        REQUIRE(bundle_b.state()->register_variable("legacy_wide"));
        REQUIRE(bundle_b.state()->register_flag("target_only"));
        const DialogueWrite initial_b[] = {
            flag_write("legacy_gate", false),
            flag_write("target_only", true),
            variable_write("trust", 99),
        };
        REQUIRE(bundle_b.state()->commit(initial_b));
        CHECK(bundle_b.restore(archive) == StorySaveError::None);
    }
};

TEST_CASE("Dialogue bundle cold save restores state, cursor and locale into a fresh world") {
    SavedFixture fixture;
    const auto unstarted = [&] {
        ScenarioState scene;
        FlagStore flags;
        DialogueBundle idle(scene, flags, 700u, "en");
        return idle.save();
    }();
    REQUIRE_FALSE(unstarted.has_value());
    CHECK(unstarted.error() == StorySaveError::InvalidState);

    CHECK(fixture.decoded.scenario == fixture.scenario_a);
    CHECK(fixture.decoded.flag_words == fixture.flags_a.words);
    CHECK(fixture.decoded.cursor == fixture.saved_cursor);
    CHECK_EQ(fixture.decoded.named_flags.size(), fixture.bundle_a.state()->named_flags().size());
    CHECK_EQ(fixture.decoded.named_variables.size(), fixture.bundle_a.state()->named_variables().size());
    const auto reencoded = encode_story_state(fixture.decoded);
    REQUIRE(reencoded.has_value());
    CHECK(*reencoded == fixture.archive);

    CHECK(fixture.scenario_b == fixture.scenario_a);
    CHECK(fixture.flags_b.words == fixture.flags_a.words);
    CHECK_EQ(fixture.flags_b.script_vars, (std::vector<i32>{777, -888}));
    CHECK(fixture.bundle_b.cursor() == fixture.saved_cursor);
    CHECK_EQ(fixture.bundle_b.frame().node_id, "ask");
    CHECK_EQ(fixture.bundle_b.frame().text, kAskJa);
    REQUIRE(fixture.bundle_b.set_locale("en"));
    CHECK_EQ(fixture.bundle_b.frame().text, kAskEn);
    bool flag = false;
    i64 value = 0;
    REQUIRE(fixture.bundle_b.state()->read_flag("legacy_gate", flag));
    CHECK(flag);
    REQUIRE(fixture.bundle_b.state()->read_flag("target_only", flag));
    CHECK(flag);
    REQUIRE(fixture.bundle_b.state()->read_flag("shared_apple", flag));
    CHECK_FALSE(flag);
    REQUIRE(fixture.bundle_b.state()->read_variable("legacy_wide", value));
    CHECK_EQ(value, std::numeric_limits<i64>::min());
    REQUIRE(fixture.bundle_b.state()->read_variable("trust", value));
    CHECK_EQ(value, 3);

    REQUIRE(fixture.bundle_a.choose("share"));
    REQUIRE(fixture.bundle_b.choose("share"));
    CHECK(fixture.bundle_a.cursor() == fixture.bundle_b.cursor());
    CHECK_EQ(fixture.bundle_a.frame().node_id, "trusted");
    CHECK_EQ(fixture.bundle_b.frame().node_id, "trusted");
    CHECK_EQ(fixture.bundle_b.frame().text, "Trusted.");
    CHECK(fixture.scenario_b == fixture.scenario_a);
    CHECK(fixture.flags_b.words == fixture.flags_a.words);
    CHECK_EQ(fixture.flags_b.script_vars, (std::vector<i32>{777, -888}));
    CHECK_EQ(fixture.scenario_b.scenario_id, 2);
    REQUIRE(fixture.bundle_b.state()->read_variable("trust", value));
    CHECK_EQ(value, 4);
    REQUIRE(fixture.bundle_b.state()->read_flag("shared_apple", flag));
    CHECK(flag);
    REQUIRE(fixture.bundle_b.state()->read_flag("orchard_blessed", flag));
    CHECK(flag);
    const auto named_flags_a = fixture.bundle_a.state()->named_flags();
    const auto named_flags_b = fixture.bundle_b.state()->named_flags();
    REQUIRE_EQ(named_flags_b.size(), named_flags_a.size() + 1u);
    for (const auto& entry : named_flags_a) {
        const auto found = std::ranges::find(named_flags_b, entry.key, &DialogueState::NamedFlag::key);
        REQUIRE(found != named_flags_b.end());
        CHECK_EQ(found->value, entry.value);
    }
    REQUIRE(fixture.bundle_b.state()->read_flag("target_only", flag));
    CHECK(flag);
    const auto named_variables_a = fixture.bundle_a.state()->named_variables();
    const auto named_variables_b = fixture.bundle_b.state()->named_variables();
    REQUIRE(std::ranges::equal(named_variables_a, named_variables_b));

    REQUIRE(fixture.bundle_a.advance());
    REQUIRE(fixture.bundle_b.advance());
    CHECK(fixture.bundle_a.status() == DialogueStatus::Ended);
    CHECK(fixture.bundle_b.status() == DialogueStatus::Ended);
    CHECK(fixture.bundle_a.cursor() == fixture.bundle_b.cursor());
    const auto ended_archive = fixture.bundle_a.save();
    REQUIRE(ended_archive.has_value());
    CHECK(fixture.bundle_b.restore(*ended_archive) == StorySaveError::None);
    CHECK(fixture.bundle_b.status() == DialogueStatus::Ended);
    CHECK_EQ(fixture.bundle_b.frame().node_id, "done");
    CHECK_EQ(fixture.bundle_b.frame().text, "The End");
}

TEST_CASE("Dialogue bundle restore rejects corrupt saves without touching live state") {
    SavedFixture fixture;
    const LiveState baseline = capture_live(fixture.scenario_b, fixture.flags_b, *fixture.bundle_b.state());
    const DialogueCursor baseline_cursor = fixture.bundle_b.cursor();
    const auto expect_restore_error = [&](std::span<const byte> bytes, StorySaveError expected) {
        CHECK(fixture.bundle_b.restore(bytes) == expected);
        CHECK(same_live(capture_live(fixture.scenario_b, fixture.flags_b, *fixture.bundle_b.state()), baseline));
        CHECK(fixture.bundle_b.cursor() == baseline_cursor);
        CHECK_EQ(fixture.bundle_b.frame().node_id, "ask");
    };

    expect_restore_error(std::span<const byte>{}, StorySaveError::Truncated);
    expect_restore_error(std::span<const byte>{fixture.archive.data(), story_save_header_size - 1u},
                         StorySaveError::Truncated);
    auto bad_magic = fixture.archive;
    bad_magic[0] = byte{0};
    expect_restore_error(bad_magic, StorySaveError::BadMagic);
    auto future = fixture.archive;
    foundation::base::store_le<u32>(future.data() + 4u, story_save_version + 1u);
    expect_restore_error(future, StorySaveError::UnsupportedVersion);
    auto shorter = fixture.archive;
    shorter.pop_back();
    expect_restore_error(shorter, StorySaveError::SizeMismatch);
    auto longer = fixture.archive;
    longer.push_back(byte{0});
    expect_restore_error(longer, StorySaveError::SizeMismatch);
    auto corrupt = fixture.archive;
    corrupt[story_save_header_size] ^= byte{1};
    expect_restore_error(corrupt, StorySaveError::ChecksumMismatch);

    const auto valid_payload = std::span<const byte>{fixture.archive.data() + story_save_header_size,
                                                     fixture.archive.size() - story_save_header_size};
    std::vector<byte> malformed_payload(valid_payload.begin(), valid_payload.end());
    malformed_payload[malformed_payload.size() - 2u] = byte{200};
    expect_restore_error(rebuild_archive(malformed_payload), StorySaveError::Malformed);
    std::vector<byte> huge_count(valid_payload.begin(), valid_payload.end());
    foundation::base::store_le<u64>(huge_count.data() + 32u, std::numeric_limits<u64>::max());
    expect_restore_error(rebuild_archive(huge_count), StorySaveError::Malformed);
    std::vector<byte> bad_names(valid_payload.begin(), valid_payload.end());
    REQUIRE(replace_ascii(bad_names, "legacy_gate", "12345678901"));
    expect_restore_error(rebuild_archive(bad_names), StorySaveError::InvalidIdentifier);

    StorySaveState unknown = fixture.decoded;
    unknown.named_flags.push_back({.key = "zz_unknown", .value = true});
    const auto unknown_archive = encode_story_state(unknown);
    REQUIRE(unknown_archive.has_value());
    expect_restore_error(*unknown_archive, StorySaveError::UnknownIdentifier);

    StorySaveState bad_cursor_state = fixture.decoded;
    bad_cursor_state.cursor.node = "missing_node";
    const auto bad_cursor_archive = encode_story_state(bad_cursor_state);
    REQUIRE(bad_cursor_archive.has_value());
    expect_restore_error(*bad_cursor_archive, StorySaveError::InvalidCursor);

    StorySaveState bad_identifier = fixture.decoded;
    bad_identifier.named_flags.clear();
    bad_identifier.named_flags.push_back({.key = "123", .value = false});
    const auto bad_identifier_encoded = encode_story_state(bad_identifier);
    REQUIRE_FALSE(bad_identifier_encoded.has_value());
    CHECK(bad_identifier_encoded.error() == StorySaveError::InvalidIdentifier);
    StorySaveState bad_enum = fixture.decoded;
    bad_enum.cursor.status = static_cast<DialogueStatus>(200);
    const auto bad_enum_encoded = encode_story_state(bad_enum);
    REQUIRE_FALSE(bad_enum_encoded.has_value());
    CHECK(bad_enum_encoded.error() == StorySaveError::InvalidState);
}

} // namespace
