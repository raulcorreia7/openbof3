#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <engine/base/bytes.hpp>
#include <engine/base/hash.hpp>
#include <engine/base/io/vfs.hpp>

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

std::string ReadFixture() {
    const auto path = std::filesystem::path{TESTS_DIR} / "fixtures" / "dialogue.toml";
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

    void Add(std::string_view locale, std::string_view key, std::string_view text) {
        entries.push_back({std::string(locale), std::string(key), std::string(text)});
    }
};

std::string_view ResolveText(void* user, std::string_view key, std::string_view locale) noexcept {
    const auto& texts = *static_cast<const Texts*>(user);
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
    texts.Add("en", "orchard.choice.share", kShareEn);
    texts.Add("en", "orchard.choice.keep", kKeepEn);
    texts.Add("en", "orchard.choice.leave", kLeaveEn);
    texts.Add("en", "orchard.trusted", "Trusted.");
    texts.Add("en", "orchard.farewell", "Farewell.");
    texts.Add("en", "orchard.ending", "The End");

    texts.Add("ja", "mira", "ミラ");
    texts.Add("ja", "orchard.arrival", kArrivalJa);
    texts.Add("ja", "orchard.ask", kAskJa);
    texts.Add("ja", "orchard.choice.share", kShareJa);
    texts.Add("ja", "orchard.choice.keep", "りんごを取っておく");
    texts.Add("ja", "orchard.choice.leave", "立ち去る");
    texts.Add("ja", "orchard.trusted", "信頼。");
    texts.Add("ja", "orchard.farewell", "さようなら。");
    texts.Add("ja", "orchard.ending", "終わり");
}

std::vector<byte> BytesOf(std::string_view text) {
    std::vector<byte> bytes(text.size());
    for (usize i = 0; i < text.size(); ++i) bytes[i] = static_cast<byte>(static_cast<unsigned char>(text[i]));
    return bytes;
}

std::shared_ptr<const io::Mount> MemoryMount(std::vector<io::NamedBytes> files) {
    auto made = io::MakeMemoryMount(std::move(files));
    REQUIRE_MESSAGE(made.has_value(), "memory mount failed");
    return *made;
}

io::Vfs MakeLibrary(std::vector<io::NamedBytes> files) {
    io::Vfs library;
    auto mount = MemoryMount(std::move(files));
    (void)library.Add(std::move(mount));
    return library;
}

void RequireOk(const std::expected<void, std::string>& result) {
    const std::string message = result ? std::string{} : result.error();
    REQUIRE_MESSAGE(result.has_value(), message);
}

void ReplaceAll(std::string& text, std::string_view from, std::string_view to) {
    usize position = 0;
    while ((position = text.find(from.data(), position, from.size())) != std::string::npos) {
        text.replace(position, from.size(), to.data(), to.size());
        position += to.size();
    }
}

DialogueWrite FlagWrite(std::string_view key, bool value) {
    return {.key = key, .kind = DialogueValueKind::Flag, .flag = value};
}

DialogueWrite VariableWrite(std::string_view key, i64 value) {
    return {.value = value, .key = key, .kind = DialogueValueKind::Variable};
}

struct LiveState {
    ScenarioState scenario;
    std::vector<u64> words;
    std::vector<i32> script_vars;
    std::vector<DialogueState::NamedFlag> named_flags;
    std::vector<DialogueState::NamedVariable> named_variables;
};

LiveState CaptureLive(const ScenarioState& scenario, const FlagStore& flags, const DialogueState& state) {
    const auto named_flags = state.NamedFlags();
    const auto named_variables = state.NamedVariables();
    return {
        .scenario = scenario,
        .words = flags.words,
        .script_vars = flags.script_vars,
        .named_flags = std::vector<DialogueState::NamedFlag>(named_flags.begin(), named_flags.end()),
        .named_variables = std::vector<DialogueState::NamedVariable>(named_variables.begin(), named_variables.end()),
    };
}

bool SameLive(const LiveState& lhs, const LiveState& rhs) {
    return lhs.scenario == rhs.scenario && lhs.words == rhs.words && lhs.script_vars == rhs.script_vars &&
           lhs.named_flags == rhs.named_flags && lhs.named_variables == rhs.named_variables;
}

void FillScenario(ScenarioState& scenario) {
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

void FillFlags(FlagStore& flags) {
    flags.words = {0x8000000000000001ULL, 0u, 0u, 0xFFFF'FFFF'FFFF'FFFFULL};
    flags.script_vars = {111, -222, 333};
}

StoryArchive RebuildArchive(std::span<const byte> payload) {
    StoryArchive archive;
    archive.reserve(kStorySaveHeaderSize + payload.size());
    core::AppendLe<u32>(archive, kStorySaveMagic);
    core::AppendLe<u32>(archive, kStorySaveVersion);
    core::AppendLe<u64>(archive, static_cast<u64>(payload.size()));
    core::AppendLe<u32>(archive, core::Crc32(payload));
    archive.insert(archive.end(), payload.begin(), payload.end());
    return archive;
}

bool ReplaceAscii(std::vector<byte>& bytes, std::string_view from, std::string_view to) {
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
    io::Vfs library;
    ScenarioState scene;
    FlagStore flags;
    DialogueBundle bundle;

    OrchardWorld()
        : fixture(ReadFixture()),
          library(MakeLibrary({{std::string(kOrchardPath), BytesOf(fixture)}, {"orchard.toml", BytesOf(kDecoyStory)}})),
          bundle(scene, flags, 700u, "en") {
        scene.scenario_id = 1;
        scene.variables = {10, 20, 30, 40};
        AddOrchardTexts(texts);
        bundle.SetTextResolver(ResolveText, &texts);
        bundle.Menu().lines_per_page = 2;
        bundle.Menu().choices_per_page = 2;
    }
};

TEST_CASE("Dialogue bundle loads, pages, navigates guards and commits choices") {
    OrchardWorld world;
    auto& bundle = world.bundle;
    RequireOk(bundle.Load(world.library, kOrchardPath));
    CHECK(bundle.Loaded());
    REQUIRE(bundle.Story() != nullptr);
    CHECK_EQ(bundle.Story()->id, "orchard_gate");
    CHECK(bundle.Valid());
    CHECK(bundle.Diagnostics().empty());
    CHECK(bundle.Status() == DialogueStatus::Empty);
    REQUIRE(bundle.Start());
    CHECK_EQ(bundle.Frame().node_id, "arrival");
    CHECK(bundle.Frame().text_resolved);
    CHECK(bundle.Frame().speaker_resolved);
    CHECK_EQ(bundle.Frame().speaker, "Mira");
    CHECK_EQ(bundle.Frame().text, kArrivalEn);

    auto page = bundle.Page();
    CHECK_EQ(page.pages, 3u);
    CHECK_EQ(page.page, 0u);
    CHECK(page.first);
    CHECK_FALSE(page.last);
    CHECK_EQ(page.text, kArrivalPage0En);
    auto step = bundle.MenuStep({.confirm = true});
    CHECK(step.mode == DialogueMenu::Mode::Text);
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(step.moved);
    CHECK_EQ(bundle.Page().text, "wait for harvest.");
    step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK_EQ(bundle.Page().text, "A second page.");
    CHECK(bundle.Page().last);
    step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Advance);
    REQUIRE(bundle.Advance());
    CHECK_EQ(bundle.Frame().node_id, "ask");
    CHECK_EQ(bundle.Frame().text, kAskEn);

    auto view = bundle.Choices();
    CHECK_FALSE(view.open);
    CHECK(view.has_available);
    CHECK_EQ(view.selected, 0u);
    CHECK_EQ(view.pages, 2u);
    REQUIRE_EQ(view.items.size(), 2u);
    CHECK_EQ(view.items[0].id, "share");
    CHECK(view.items[0].resolved);
    CHECK_EQ(view.items[0].text, kShareEn);
    CHECK_EQ(view.items[1].id, "keep");

    step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.Choices().open);
    step = bundle.MenuStep({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.SelectedChoice(), "keep");
    step = bundle.MenuStep({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.SelectedChoice(), "leave");
    view = bundle.Choices();
    CHECK_EQ(view.selected, 2u);
    CHECK_EQ(view.first, 2u);
    CHECK_EQ(view.page, 1u);
    REQUIRE_EQ(view.items.size(), 1u);
    CHECK_EQ(view.items[0].id, "leave");
    step = bundle.MenuStep({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.SelectedChoice(), "share");

    const DialogueCursor before_cancel = bundle.Cursor();
    step = bundle.MenuStep({.confirm = true, .cancel = true});
    CHECK(step.action == DialogueMenu::Action::Cancel);
    CHECK(bundle.Cursor() == before_cancel);
    bool shared = true;
    REQUIRE(bundle.State()->ReadFlag("shared_apple", shared));
    CHECK_FALSE(shared);

    const DialogueWrite dismiss[] = {FlagWrite("dismissed", true)};
    REQUIRE(bundle.State()->Commit(dismiss));
    REQUIRE(bundle.Refresh());
    step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.Choices().open);
    CHECK_EQ(bundle.SelectedChoice(), "share");
    step = bundle.MenuStep({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.SelectedChoice(), "keep");
    step = bundle.MenuStep({.down = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.SelectedChoice(), "share");
    step = bundle.MenuStep({.up = true});
    CHECK(step.moved);
    CHECK_EQ(bundle.SelectedChoice(), "keep");
    CHECK(bundle.Frame().choices[2].state == DialogueChoiceState::Unavailable);
    const DialogueWrite allow[] = {FlagWrite("dismissed", false)};
    REQUIRE(bundle.State()->Commit(allow));
    REQUIRE(bundle.Refresh());
    CHECK(bundle.Frame().choices[2].state == DialogueChoiceState::Available);
    CHECK_EQ(bundle.SelectedChoice(), "keep");

    REQUIRE(bundle.Choose("keep"));
    CHECK_EQ(bundle.Frame().node_id, "farewell");
    CHECK_EQ(bundle.Frame().text, "Farewell.");
    CHECK_FALSE(bundle.Frame().speaker_resolved);
    i64 trust = 0;
    REQUIRE(bundle.State()->ReadVariable("trust", trust));
    CHECK_EQ(trust, -1);
    bool kept = false;
    REQUIRE(bundle.State()->ReadFlag("kept_apple", kept));
    CHECK(kept);
    bool blessed = true;
    REQUIRE(bundle.State()->ReadFlag("orchard_blessed", blessed));
    CHECK_FALSE(blessed);
    CHECK_EQ(world.scene.scenario_id, 1);
    CHECK_EQ(world.scene.variables, (std::vector<i32>{10, 20, 30, 40}));
    CHECK(world.flags.words.empty());
    REQUIRE(bundle.Advance());
    CHECK(bundle.Status() == DialogueStatus::Ended);
    CHECK_EQ(bundle.Frame().ending_key, "orchard.ending");
    CHECK_EQ(bundle.Frame().text, "The End");
    CHECK(DialogueMenu::CurrentMode(bundle.Frame()) == DialogueMenu::Mode::Ended);
    CHECK(bundle.MenuStep({.confirm = true}).action == DialogueMenu::Action::Close);
}

TEST_CASE("Dialogue bundle load resets named state while reload preserves it") {
    constexpr std::string_view kSecond = R"toml(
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
    RequireOk(bundle.LoadSource(ReadFixture()));
    REQUIRE(bundle.Start());
    REQUIRE(bundle.Advance());
    REQUIRE(bundle.Choose("share"));
    bool shared = false;
    i64 trust = 0;
    REQUIRE(bundle.State()->ReadFlag("shared_apple", shared));
    CHECK(shared);
    REQUIRE(bundle.State()->ReadVariable("trust", trust));
    CHECK_EQ(trust, 1);

    RequireOk(bundle.LoadSource(kSecond));
    CHECK(bundle.Status() == DialogueStatus::Empty);
    REQUIRE(bundle.State()->ReadFlag("shared_apple", shared));
    CHECK_FALSE(shared);
    CHECK_FALSE(bundle.State()->ReadFlag("trust", shared));
    CHECK_FALSE(bundle.State()->ReadVariable("trust", trust));

    REQUIRE(bundle.Start());
    REQUIRE(bundle.Advance());
    bool saw_guarded = false;
    for (const auto& choice : bundle.Frame().choices) {
        if (choice.id == "guarded") {
            saw_guarded = true;
            CHECK(choice.state == DialogueChoiceState::Unavailable);
        }
    }
    CHECK(saw_guarded);
    CHECK(bundle.SelectedChoice() == "fallback");

    const auto archive = bundle.Save();
    REQUIRE(archive.has_value());
    ScenarioState fresh_scene;
    FlagStore fresh_flags;
    DialogueBundle fresh(fresh_scene, fresh_flags, 700u, "en");
    RequireOk(fresh.LoadSource(kSecond));
    CHECK(fresh.Restore(*archive) == StorySaveError::None);
    CHECK(fresh.Status() == DialogueStatus::Active);
    CHECK_EQ(fresh.Frame().node_id, "pick");
    CHECK(fresh.Cursor() == bundle.Cursor());

    REQUIRE(bundle.Choose("fallback"));
    CHECK(bundle.Status() == DialogueStatus::Ended);
    bool kept = false;
    REQUIRE(bundle.State()->ReadFlag("kept_b", kept));
    CHECK(kept);
    RequireOk(bundle.ReloadSource(kSecond));
    CHECK(bundle.Status() == DialogueStatus::Ended);
    CHECK_EQ(bundle.Frame().node_id, "end");
    REQUIRE(bundle.State()->ReadFlag("kept_b", kept));
    CHECK(kept);
}

TEST_CASE("Dialogue bundle load and reload keep live state intact on failure") {
    const std::string orchard = ReadFixture();
    std::string v2(orchard);
    ReplaceAll(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    std::string missing_ask(orchard);
    ReplaceAll(missing_ask, "\"ask\"", "\"ask_gone\"");
    const auto library = MakeLibrary({
        {std::string(kOrchardPath), BytesOf(orchard)},
        {"orchard.toml", BytesOf(kDecoyStory)},
        {"broken.toml", BytesOf(kBrokenStory)},
        {"narratives/v2.toml", BytesOf(v2)},
        {"narratives/gone.toml", BytesOf(missing_ask)},
        {"narratives/broken.toml", BytesOf(kBrokenStory)},
    });

    ScenarioState scene{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore flags;
    DialogueBundle bundle(scene, flags, 700u, "en");
    const auto idle_save = bundle.Save();
    REQUIRE_FALSE(idle_save.has_value());
    CHECK(idle_save.error() == StorySaveError::InvalidState);
    CHECK_FALSE(bundle.Refresh());

    auto result = bundle.Load(library, "missing.toml");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().starts_with("missing.toml: "));
    CHECK(result.error().find("not found") != std::string::npos);
    CHECK_FALSE(bundle.Loaded());

    result = bundle.Load(library, kOrchardPath, 32u);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().starts_with("narratives/orchard.toml: "));
    CHECK(result.error().find("too large") != std::string::npos);
    CHECK_FALSE(bundle.Loaded());

    result = bundle.Load(library, "broken.toml");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().starts_with("broken.toml: "));
    CHECK(result.error().find("dialogue:") != std::string::npos);
    CHECK_FALSE(bundle.Loaded());

    RequireOk(bundle.Load(library, "orchard.toml"));
    REQUIRE(bundle.Story() != nullptr);
    CHECK_EQ(bundle.Story()->id, "decoy");
    RequireOk(bundle.Load(library, kOrchardPath));
    REQUIRE(bundle.Story() != nullptr);
    CHECK_EQ(bundle.Story()->id, "orchard_gate");
    result = bundle.Load(library, "broken.toml");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(bundle.Story() != nullptr);
    CHECK_EQ(bundle.Story()->id, "orchard_gate");

    Texts texts;
    AddOrchardTexts(texts);
    bundle.SetTextResolver(ResolveText, &texts);
    bundle.Menu().lines_per_page = 2;
    REQUIRE(bundle.Start());
    REQUIRE(bundle.Advance());
    REQUIRE(bundle.State()->RegisterFlag("extra_flag"));
    REQUIRE(bundle.State()->RegisterVariable("extra_var"));
    const DialogueWrite named[] = {
        FlagWrite("dismissed", true),
        FlagWrite("extra_flag", true),
        VariableWrite("extra_var", -77),
        VariableWrite("trust", 5),
    };
    REQUIRE(bundle.State()->Commit(named));
    auto step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK_EQ(bundle.Page().page, 1u);
    const DialogueCursor active_cursor = bundle.Cursor();

    RequireOk(bundle.Reload(library, "narratives/v2.toml"));
    CHECK_EQ(bundle.Story()->id, "orchard_gate");
    CHECK(bundle.Cursor() == active_cursor);
    CHECK_EQ(bundle.Frame().node_id, "ask");
    CHECK_EQ(bundle.Frame().text_key, "orchard.ask.v2");
    CHECK(bundle.Frame().text_resolved);
    CHECK_EQ(bundle.Frame().text, kAskV2En);
    CHECK_EQ(bundle.Page().page, 0u);
    bool flag = false;
    i64 value = 0;
    REQUIRE(bundle.State()->ReadFlag("extra_flag", flag));
    CHECK(flag);
    REQUIRE(bundle.State()->ReadVariable("extra_var", value));
    CHECK_EQ(value, -77);
    REQUIRE(bundle.State()->ReadVariable("trust", value));
    CHECK_EQ(value, 5);

    const DialogueCursor before_fail = bundle.Cursor();
    auto failed = bundle.Reload(library, "narratives/broken.toml");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().starts_with("narratives/broken.toml: "));
    CHECK(failed.error().find("dialogue:") != std::string::npos);
    CHECK(bundle.Cursor() == before_fail);
    CHECK_EQ(bundle.Frame().text_key, "orchard.ask.v2");

    failed = bundle.Reload(library, "narratives/gone.toml");
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().find("cursor cannot resume") != std::string::npos);
    CHECK(bundle.Cursor() == before_fail);
    CHECK_EQ(bundle.Frame().text_key, "orchard.ask.v2");

    failed = bundle.Reload(library, "narratives/v2.toml", 16u);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().find("too large") != std::string::npos);
    CHECK_EQ(bundle.Frame().text_key, "orchard.ask.v2");

    const DialogueCursor trusted_cursor{.story = "orchard_gate", .node = "trusted", .status = DialogueStatus::Active};
    RequireOk(bundle.Reload(library, "narratives/v2.toml", DialogueBundle::kMaxSourceBytes, &trusted_cursor));
    CHECK_EQ(bundle.Frame().node_id, "trusted");
    CHECK_EQ(bundle.Frame().text, "Trusted.");
    CHECK(bundle.Cursor() == trusted_cursor);
    const DialogueCursor bad_cursor{.story = "orchard_gate", .node = "nowhere", .status = DialogueStatus::Active};
    failed = bundle.Reload(library, "narratives/v2.toml", DialogueBundle::kMaxSourceBytes, &bad_cursor);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().find("cursor cannot resume") != std::string::npos);
    CHECK(bundle.Cursor() == trusted_cursor);
    CHECK_EQ(bundle.Frame().node_id, "trusted");

    CHECK_FALSE(bundle.Resume(DialogueCursor{.story = "other", .node = "ask", .status = DialogueStatus::Active}));
    CHECK_FALSE(
        bundle.Resume(DialogueCursor{.story = "orchard_gate", .node = "missing", .status = DialogueStatus::Active}));
    CHECK_FALSE(
        bundle.Resume(DialogueCursor{.story = "orchard_gate", .node = "done", .status = DialogueStatus::Active}));
    CHECK_FALSE(
        bundle.Resume(DialogueCursor{.story = "orchard_gate", .node = "trusted", .status = DialogueStatus::Ended}));
    CHECK_FALSE(bundle.Resume(DialogueCursor{.story = "orchard_gate",
                                             .node = "trusted",
                                             .status = DialogueStatus::Blocked,
                                             .blocked = DialogueBlock::None}));
    CHECK_FALSE(bundle.Resume(DialogueCursor{}));
    CHECK(bundle.Cursor() == trusted_cursor);
    CHECK(bundle.Resume(before_fail));
    CHECK(bundle.Cursor() == active_cursor);
    CHECK_EQ(bundle.Frame().text_key, "orchard.ask.v2");

    ScenarioState fresh_scene;
    FlagStore fresh_flags;
    DialogueBundle fresh(fresh_scene, fresh_flags, 700u, "en");
    fresh.SetTextResolver(ResolveText, &texts);
    RequireOk(fresh.Load(library, kOrchardPath));
    RequireOk(fresh.Reload(library, "narratives/v2.toml"));
    CHECK(fresh.Status() == DialogueStatus::Empty);
    REQUIRE(fresh.Start());
    REQUIRE(fresh.Advance());
    CHECK_EQ(fresh.Frame().text_key, "orchard.ask.v2");
}

TEST_CASE("Dialogue bundle switches locale, falls back to keys and survives moves") {
    const std::string orchard = ReadFixture();
    std::string v2(orchard);
    ReplaceAll(v2, "\"orchard.ask\"", "\"orchard.ask.v2\"");
    const auto library =
        MakeLibrary({{std::string(kOrchardPath), BytesOf(orchard)}, {"narratives/v2.toml", BytesOf(v2)}});
    Texts texts;
    AddOrchardTexts(texts);
    ScenarioState scene{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore flags;
    DialogueBundle bundle(scene, flags, 700u, "en");
    bundle.SetTextResolver(ResolveText, &texts);
    bundle.Menu().lines_per_page = 2;
    RequireOk(bundle.Load(library, kOrchardPath));
    REQUIRE(bundle.Start());
    CHECK_EQ(bundle.Frame().speaker, "Mira");
    CHECK_EQ(bundle.Frame().text, kArrivalEn);
    REQUIRE(bundle.SetLocale("ja"));
    CHECK_EQ(bundle.Frame().node_id, "arrival");
    CHECK(bundle.Frame().text_resolved);
    CHECK_EQ(bundle.Frame().speaker, "ミラ");
    CHECK_EQ(bundle.Frame().text, kArrivalJa);
    CHECK_NE(bundle.Page().text, kArrivalJa);
    auto step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.Page().last);
    step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Advance);
    REQUIRE(bundle.Advance());
    CHECK_EQ(bundle.Frame().text, kAskJa);
    REQUIRE(bundle.SetLocale("en"));
    CHECK_EQ(bundle.Frame().node_id, "ask");
    CHECK_EQ(bundle.Frame().text, kAskEn);
    step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    CHECK(bundle.Choices().open);
    REQUIRE(bundle.SetLocale("ja"));
    CHECK_EQ(bundle.Frame().text, kAskJa);
    step = bundle.MenuStep({.confirm = true});
    CHECK(step.action == DialogueMenu::Action::Page);
    const auto view = bundle.Choices();
    CHECK(view.open);
    CHECK(view.has_available);
    REQUIRE(view.items.size() >= 1u);
    CHECK(view.items[0].resolved);
    CHECK_EQ(view.items[0].text_key, "orchard.choice.share");
    CHECK_EQ(view.items[0].text, kShareJa);

    ScenarioState bare_scene;
    FlagStore bare_flags;
    DialogueBundle bare(bare_scene, bare_flags, 100u, "en");
    bare.SetTextResolver(ResolveText, &texts);
    constexpr std::string_view kBareStory = R"toml(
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
    RequireOk(bare.LoadSource(kBareStory));
    REQUIRE(bare.Start());
    CHECK_EQ(bare.Frame().text, "bare.missing");
    CHECK_FALSE(bare.Frame().text_resolved);
    CHECK_EQ(bare.Frame().speaker, "nobody");
    CHECK_FALSE(bare.Frame().speaker_resolved);
    REQUIRE(bare.Advance());
    CHECK(bare.Status() == DialogueStatus::Ended);
    CHECK_EQ(bare.Frame().ending_key, "bare.ending");
    CHECK_EQ(bare.Frame().text, "bare.ending");
    CHECK_FALSE(bare.Frame().text_resolved);

    ScenarioState move_scene{.scenario_id = 1, .variables = {1, 2, 3, 4}};
    FlagStore move_flags;
    DialogueBundle moving(move_scene, move_flags, 700u, "en");
    moving.SetTextResolver(ResolveText, &texts);
    RequireOk(moving.Load(library, "narratives/v2.toml"));
    REQUIRE(moving.Start());
    REQUIRE(moving.Advance());
    const DialogueWrite named[] = {VariableWrite("trust", 5)};
    REQUIRE(moving.State()->Commit(named));
    DialogueBundle moved = std::move(moving);
    CHECK(moved.Loaded());
    CHECK_EQ(moved.Frame().node_id, "ask");
    CHECK_EQ(moved.Frame().text, kAskV2En);
    ScenarioState target_scene;
    FlagStore target_flags;
    DialogueBundle target(target_scene, target_flags, 700u, "en");
    target.SetTextResolver(ResolveText, &texts);
    target = std::move(moved);
    CHECK_EQ(target.Frame().node_id, "ask");
    CHECK_EQ(target.Frame().text, kAskV2En);
    REQUIRE(target.Choose("keep"));
    CHECK_EQ(target.Frame().node_id, "trusted");
    CHECK_EQ(target.Frame().text, "Trusted.");
    i64 value = 0;
    REQUIRE(target.State()->ReadVariable("trust", value));
    CHECK_EQ(value, 4);
    bool blessed = false;
    REQUIRE(target.State()->ReadFlag("orchard_blessed", blessed));
    CHECK(blessed);
    CHECK_EQ(move_scene.scenario_id, 2);
}

struct SavedFixture {
    std::string orchard;
    Texts texts;
    io::Vfs library;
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
        : orchard(ReadFixture()), library(MakeLibrary({{std::string(kOrchardPath), BytesOf(orchard)}})),
          bundle_a(scenario_a, flags_a, 700u, "en"), bundle_b(scenario_b, flags_b, 700u, "ja") {
        AddOrchardTexts(texts);
        FillScenario(scenario_a);
        FillFlags(flags_a);
        bundle_a.SetTextResolver(ResolveText, &texts);
        RequireOk(bundle_a.Load(library, kOrchardPath));
        REQUIRE(bundle_a.Start());
        REQUIRE(bundle_a.Advance());
        REQUIRE(bundle_a.State()->RegisterFlag("legacy_gate"));
        REQUIRE(bundle_a.State()->RegisterVariable("legacy_wide"));
        const DialogueWrite initial_a[] = {
            FlagWrite("legacy_gate", true),
            VariableWrite("legacy_wide", std::numeric_limits<i64>::min()),
            VariableWrite("trust", 3),
        };
        REQUIRE(bundle_a.State()->Commit(initial_a));
        saved_cursor = bundle_a.Cursor();
        auto result = bundle_a.Save();
        REQUIRE(result.has_value());
        archive = std::move(*result);
        auto parsed = DecodeStoryState(archive);
        REQUIRE(parsed.has_value());
        decoded = *parsed;

        scenario_b.scenario_id = 42;
        scenario_b.flags = 7u;
        scenario_b.mode = 9u;
        scenario_b.variables = {9, 8};
        flags_b.words = {0x1234ULL};
        flags_b.script_vars = {777, -888};
        bundle_b.SetTextResolver(ResolveText, &texts);
        RequireOk(bundle_b.Load(library, kOrchardPath));
        REQUIRE(bundle_b.State()->RegisterFlag("legacy_gate"));
        REQUIRE(bundle_b.State()->RegisterVariable("legacy_wide"));
        REQUIRE(bundle_b.State()->RegisterFlag("target_only"));
        const DialogueWrite initial_b[] = {
            FlagWrite("legacy_gate", false),
            FlagWrite("target_only", true),
            VariableWrite("trust", 99),
        };
        REQUIRE(bundle_b.State()->Commit(initial_b));
        CHECK(bundle_b.Restore(archive) == StorySaveError::None);
    }
};

TEST_CASE("Dialogue bundle cold save restores state, cursor and locale into a fresh world") {
    SavedFixture fixture;
    const auto unstarted = [&] {
        ScenarioState scene;
        FlagStore flags;
        DialogueBundle idle(scene, flags, 700u, "en");
        return idle.Save();
    }();
    REQUIRE_FALSE(unstarted.has_value());
    CHECK(unstarted.error() == StorySaveError::InvalidState);

    CHECK(fixture.decoded.scenario == fixture.scenario_a);
    CHECK(fixture.decoded.flag_words == fixture.flags_a.words);
    CHECK(fixture.decoded.cursor == fixture.saved_cursor);
    CHECK_EQ(fixture.decoded.named_flags.size(), fixture.bundle_a.State()->NamedFlags().size());
    CHECK_EQ(fixture.decoded.named_variables.size(), fixture.bundle_a.State()->NamedVariables().size());
    const auto reencoded = EncodeStoryState(fixture.decoded);
    REQUIRE(reencoded.has_value());
    CHECK(*reencoded == fixture.archive);

    CHECK(fixture.scenario_b == fixture.scenario_a);
    CHECK(fixture.flags_b.words == fixture.flags_a.words);
    CHECK_EQ(fixture.flags_b.script_vars, (std::vector<i32>{777, -888}));
    CHECK(fixture.bundle_b.Cursor() == fixture.saved_cursor);
    CHECK_EQ(fixture.bundle_b.Frame().node_id, "ask");
    CHECK_EQ(fixture.bundle_b.Frame().text, kAskJa);
    REQUIRE(fixture.bundle_b.SetLocale("en"));
    CHECK_EQ(fixture.bundle_b.Frame().text, kAskEn);
    bool flag = false;
    i64 value = 0;
    REQUIRE(fixture.bundle_b.State()->ReadFlag("legacy_gate", flag));
    CHECK(flag);
    REQUIRE(fixture.bundle_b.State()->ReadFlag("target_only", flag));
    CHECK(flag);
    REQUIRE(fixture.bundle_b.State()->ReadFlag("shared_apple", flag));
    CHECK_FALSE(flag);
    REQUIRE(fixture.bundle_b.State()->ReadVariable("legacy_wide", value));
    CHECK_EQ(value, std::numeric_limits<i64>::min());
    REQUIRE(fixture.bundle_b.State()->ReadVariable("trust", value));
    CHECK_EQ(value, 3);

    REQUIRE(fixture.bundle_a.Choose("share"));
    REQUIRE(fixture.bundle_b.Choose("share"));
    CHECK(fixture.bundle_a.Cursor() == fixture.bundle_b.Cursor());
    CHECK_EQ(fixture.bundle_a.Frame().node_id, "trusted");
    CHECK_EQ(fixture.bundle_b.Frame().node_id, "trusted");
    CHECK_EQ(fixture.bundle_b.Frame().text, "Trusted.");
    CHECK(fixture.scenario_b == fixture.scenario_a);
    CHECK(fixture.flags_b.words == fixture.flags_a.words);
    CHECK_EQ(fixture.flags_b.script_vars, (std::vector<i32>{777, -888}));
    CHECK_EQ(fixture.scenario_b.scenario_id, 2);
    REQUIRE(fixture.bundle_b.State()->ReadVariable("trust", value));
    CHECK_EQ(value, 4);
    REQUIRE(fixture.bundle_b.State()->ReadFlag("shared_apple", flag));
    CHECK(flag);
    REQUIRE(fixture.bundle_b.State()->ReadFlag("orchard_blessed", flag));
    CHECK(flag);
    const auto named_flags_a = fixture.bundle_a.State()->NamedFlags();
    const auto named_flags_b = fixture.bundle_b.State()->NamedFlags();
    REQUIRE_EQ(named_flags_b.size(), named_flags_a.size() + 1u);
    for (const auto& entry : named_flags_a) {
        const auto found = std::ranges::find(named_flags_b, entry.key, &DialogueState::NamedFlag::key);
        REQUIRE(found != named_flags_b.end());
        CHECK_EQ(found->value, entry.value);
    }
    REQUIRE(fixture.bundle_b.State()->ReadFlag("target_only", flag));
    CHECK(flag);
    const auto named_variables_a = fixture.bundle_a.State()->NamedVariables();
    const auto named_variables_b = fixture.bundle_b.State()->NamedVariables();
    REQUIRE(std::ranges::equal(named_variables_a, named_variables_b));

    REQUIRE(fixture.bundle_a.Advance());
    REQUIRE(fixture.bundle_b.Advance());
    CHECK(fixture.bundle_a.Status() == DialogueStatus::Ended);
    CHECK(fixture.bundle_b.Status() == DialogueStatus::Ended);
    CHECK(fixture.bundle_a.Cursor() == fixture.bundle_b.Cursor());
    const auto ended_archive = fixture.bundle_a.Save();
    REQUIRE(ended_archive.has_value());
    CHECK(fixture.bundle_b.Restore(*ended_archive) == StorySaveError::None);
    CHECK(fixture.bundle_b.Status() == DialogueStatus::Ended);
    CHECK_EQ(fixture.bundle_b.Frame().node_id, "done");
    CHECK_EQ(fixture.bundle_b.Frame().text, "The End");
}

TEST_CASE("Dialogue bundle restore rejects corrupt saves without touching live state") {
    SavedFixture fixture;
    const LiveState baseline = CaptureLive(fixture.scenario_b, fixture.flags_b, *fixture.bundle_b.State());
    const DialogueCursor baseline_cursor = fixture.bundle_b.Cursor();
    const auto expect_restore_error = [&](std::span<const byte> bytes, StorySaveError expected) {
        CHECK(fixture.bundle_b.Restore(bytes) == expected);
        CHECK(SameLive(CaptureLive(fixture.scenario_b, fixture.flags_b, *fixture.bundle_b.State()), baseline));
        CHECK(fixture.bundle_b.Cursor() == baseline_cursor);
        CHECK_EQ(fixture.bundle_b.Frame().node_id, "ask");
    };

    expect_restore_error(std::span<const byte>{}, StorySaveError::Truncated);
    expect_restore_error(std::span<const byte>{fixture.archive.data(), kStorySaveHeaderSize - 1u},
                         StorySaveError::Truncated);
    auto bad_magic = fixture.archive;
    bad_magic[0] = byte{0};
    expect_restore_error(bad_magic, StorySaveError::BadMagic);
    auto future = fixture.archive;
    core::StoreLe<u32>(future.data() + 4u, kStorySaveVersion + 1u);
    expect_restore_error(future, StorySaveError::UnsupportedVersion);
    auto shorter = fixture.archive;
    shorter.pop_back();
    expect_restore_error(shorter, StorySaveError::SizeMismatch);
    auto longer = fixture.archive;
    longer.push_back(byte{0});
    expect_restore_error(longer, StorySaveError::SizeMismatch);
    auto corrupt = fixture.archive;
    corrupt[kStorySaveHeaderSize] ^= byte{1};
    expect_restore_error(corrupt, StorySaveError::ChecksumMismatch);

    const auto valid_payload = std::span<const byte>{fixture.archive.data() + kStorySaveHeaderSize,
                                                     fixture.archive.size() - kStorySaveHeaderSize};
    std::vector<byte> malformed_payload(valid_payload.begin(), valid_payload.end());
    malformed_payload[malformed_payload.size() - 2u] = byte{200};
    expect_restore_error(RebuildArchive(malformed_payload), StorySaveError::Malformed);
    std::vector<byte> huge_count(valid_payload.begin(), valid_payload.end());
    core::StoreLe<u64>(huge_count.data() + 32u, std::numeric_limits<u64>::max());
    expect_restore_error(RebuildArchive(huge_count), StorySaveError::Malformed);
    std::vector<byte> bad_names(valid_payload.begin(), valid_payload.end());
    REQUIRE(ReplaceAscii(bad_names, "legacy_gate", "12345678901"));
    expect_restore_error(RebuildArchive(bad_names), StorySaveError::InvalidIdentifier);

    StorySaveState unknown = fixture.decoded;
    unknown.named_flags.push_back({.key = "zz_unknown", .value = true});
    const auto unknown_archive = EncodeStoryState(unknown);
    REQUIRE(unknown_archive.has_value());
    expect_restore_error(*unknown_archive, StorySaveError::UnknownIdentifier);

    StorySaveState bad_cursor_state = fixture.decoded;
    bad_cursor_state.cursor.node = "missing_node";
    const auto bad_cursor_archive = EncodeStoryState(bad_cursor_state);
    REQUIRE(bad_cursor_archive.has_value());
    expect_restore_error(*bad_cursor_archive, StorySaveError::InvalidCursor);

    StorySaveState bad_identifier = fixture.decoded;
    bad_identifier.named_flags.clear();
    bad_identifier.named_flags.push_back({.key = "123", .value = false});
    const auto bad_identifier_encoded = EncodeStoryState(bad_identifier);
    REQUIRE_FALSE(bad_identifier_encoded.has_value());
    CHECK(bad_identifier_encoded.error() == StorySaveError::InvalidIdentifier);
    StorySaveState bad_enum = fixture.decoded;
    bad_enum.cursor.status = static_cast<DialogueStatus>(200);
    const auto bad_enum_encoded = EncodeStoryState(bad_enum);
    REQUIRE_FALSE(bad_enum_encoded.has_value());
    CHECK(bad_enum_encoded.error() == StorySaveError::InvalidState);
}

} // namespace
