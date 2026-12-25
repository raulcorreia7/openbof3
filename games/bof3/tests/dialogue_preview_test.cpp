#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/schema/ui_art.hpp>
#include <bof3/types.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/platform/directory_mount.hpp>
#include <engine/sim/host_bridge.hpp>

#include "dialogue/dialogue_pack.hpp"
#include "dialogue/dialogue_preview.hpp"
#include "story/flags.hpp"
#include "ui/canvas.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3;
using namespace core;

constexpr std::string_view kProbeStory = R"toml(
version = 1
id = "probe_gate"
initial = "line"

[[nodes]]
id = "line"
kind = "line"
speaker = "probe.speaker"
text = "probe.line"
next = "done"

[[nodes]]
id = "done"
kind = "end"
ending = "probe.ending"
)toml";

constexpr std::string_view kBaseLocale = R"toml(
[probe]
speaker = "Guide"
line = "Base line"
ending = "Goodbye"
)toml";

constexpr std::string_view kOverrideLocale = R"toml(
[probe]
line = "Overlay line"
)toml";

constexpr std::string_view kMissingLocale = R"toml(
[probe]
speaker = "Guide"
line = "Base line"
)toml";

constexpr std::string_view kNonStringLocale = R"toml(
[probe]
speaker = "Guide"
line = 4
ending = "Goodbye"
)toml";

constexpr std::string_view kDuplicateLocale = R"toml(
"probe.line" = "First"
[probe]
speaker = "Guide"
line = "Second"
ending = "Goodbye"
)toml";

constexpr std::string_view kBranchStory = R"toml(
version = 1
id = "branch_start"
initial = "fork"

[[nodes]]
id = "fork"
kind = "branch"

[[nodes.edges]]
target = "done"
effects = [
    { flag = "7", op = "set" },
    { variable = "0", op = "set", value = 99 },
]

[[nodes]]
id = "done"
kind = "end"
ending = "branch.ending"
)toml";

constexpr std::string_view kBranchLocale = "branch.ending = \"Done\"\n";

constexpr std::string_view kOtherStory = R"toml(
version = 1
id = "other_gate"
initial = "line"

[[nodes]]
id = "line"
kind = "line"
text = "other.line"
next = "done"

[[nodes]]
id = "done"
kind = "end"
ending = "other.ending"
)toml";

constexpr std::string_view kOtherLocale = R"toml(
other.line = "Other line"
other.ending = "Other end"
)toml";

constexpr std::string_view kPreviewPackId = "bof3.dialogue_preview";
constexpr std::string_view kEnArrival = "The campfire holds against the dark.\nStay and share the road.";
constexpr std::string_view kEnAsk = "What will you do?";
constexpr std::string_view kEnBlessing = "The embers remember your name.";
constexpr std::string_view kJaAsk = "どうする？";
constexpr std::string_view kJaBlessing = "炭火はその名を覚えている。";

std::vector<std::byte> BytesOf(std::string_view text) {
    std::vector<std::byte> bytes(text.size());
    std::ranges::transform(text, bytes.begin(),
                           [](char ch) { return static_cast<std::byte>(static_cast<unsigned char>(ch)); });
    return bytes;
}

std::shared_ptr<const io::Mount>
MemoryMount(std::initializer_list<std::pair<std::string_view, std::string_view>> files) {
    std::vector<io::NamedBytes> entries;
    entries.reserve(files.size());
    for (const auto& [path, text] : files) entries.push_back({std::string(path), BytesOf(text)});
    auto made = io::MakeMemoryMount(std::move(entries));
    REQUIRE_MESSAGE(made.has_value(), "memory mount failed");
    return *made;
}

std::filesystem::path PreviewPackPath() {
    return std::filesystem::path{PACKS_DIR} / "dialogue_preview";
}

std::shared_ptr<const io::Mount> PreviewPackMount() {
    auto mounted = platform::MakeDirectoryMount(PreviewPackPath());
    REQUIRE_MESSAGE(mounted.has_value(), "dialogue preview pack directory mount failed");
    return *mounted;
}

sim::InputSnapshot Press(u32 key) noexcept {
    return {.pressed_mask = key};
}

struct WorldSnapshot {
    ScenarioState scenario;
    std::vector<u64> words;
};

WorldSnapshot Snapshot(const ScenarioState& scenario, const FlagStore& flags) {
    return {scenario, flags.words};
}

bool SameWorld(const WorldSnapshot& lhs, const WorldSnapshot& rhs) {
    return lhs.scenario == rhs.scenario && lhs.words == rhs.words;
}

bool HasLabel(const sim::RenderFrameOutput& frame, std::string_view text) {
    return std::ranges::any_of(frame.labels, [text](const sim::RenderLabel& label) { return label.text == text; });
}

DialoguePackSelection Selection(std::string pack_id, std::string locale = "en") {
    return {.pack_id = std::move(pack_id), .locale = std::move(locale)};
}

TEST_CASE("Dialogue pack loader merges localized layers and validates keys without world access") {
    const auto story_pack = MemoryMount({
        {"pack.toml", "[pack]\nid = \"probe.story\"\n"},
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kBaseLocale},
    });
    const auto locale_pack = MemoryMount({
        {"pack.toml", "[pack]\nid = \"probe.locale\"\n"},
        {"locales/en.toml", kOverrideLocale},
    });
    const std::array<DialoguePackLayer, 2> layers{{
        {.pack_id = "probe.story", .files = story_pack.get()},
        {.pack_id = "probe.locale", .files = locale_pack.get()},
    }};

    const auto pack = LoadDialoguePack(layers, Selection("probe.story"));
    REQUIRE_MESSAGE(pack.has_value(), pack.error());
    CHECK_EQ(pack->pack_id, "probe.story");
    CHECK_EQ(pack->story_path, "dialogue.toml");
    CHECK_EQ(pack->locale, "en");
    CHECK_EQ(pack->story.id, "probe_gate");
    CHECK_EQ(pack->texts.find("probe.speaker"), "Guide");
    CHECK_EQ(pack->texts.find("probe.line"), "Overlay line");
    CHECK_EQ(pack->texts.find("probe.ending"), "Goodbye");
    CHECK_EQ(pack->texts.entries.size(), 3u);
    CHECK(std::ranges::is_sorted(pack->texts.entries, {}, &DialogueTextEntry::key));

    const auto unselected = LoadDialoguePack(layers, Selection("probe.missing"));
    REQUIRE_FALSE(unselected.has_value());
    CHECK(unselected.error().find("not selected") != std::string::npos);

    const auto bad_locale = LoadDialoguePack(layers, Selection("probe.story", "../en"));
    REQUIRE_FALSE(bad_locale.has_value());
    CHECK(bad_locale.error().find("invalid dialogue locale") != std::string::npos);

    const auto no_story = MemoryMount({
        {"pack.toml", "[pack]\nid = \"probe.empty\"\n"},
        {"locales/en.toml", kBaseLocale},
    });
    const std::array<DialoguePackLayer, 1> no_story_layers{{{.pack_id = "probe.empty", .files = no_story.get()}}};
    const auto missing_story = LoadDialoguePack(no_story_layers, Selection("probe.empty"));
    REQUIRE_FALSE(missing_story.has_value());
    CHECK(missing_story.error().find("dialogue.toml") != std::string::npos);

    const auto no_locale = MemoryMount({{"dialogue.toml", kProbeStory}});
    const std::array<DialoguePackLayer, 1> no_locale_layers{{{.pack_id = "probe.nolocale", .files = no_locale.get()}}};
    const auto missing_locale = LoadDialoguePack(no_locale_layers, Selection("probe.nolocale"));
    REQUIRE_FALSE(missing_locale.has_value());
    CHECK(missing_locale.error().find("locales/en.toml") != std::string::npos);

    const auto missing_key_pack = MemoryMount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kMissingLocale},
    });
    const std::array<DialoguePackLayer, 1> missing_key_layers{
        {{.pack_id = "probe.missingkey", .files = missing_key_pack.get()}}};
    const auto missing_key = LoadDialoguePack(missing_key_layers, Selection("probe.missingkey"));
    REQUIRE_FALSE(missing_key.has_value());
    CHECK(missing_key.error().find("probe.ending") != std::string::npos);
    CHECK(missing_key.error().find("done") != std::string::npos);

    const auto non_string_pack = MemoryMount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kNonStringLocale},
    });
    const std::array<DialoguePackLayer, 1> non_string_layers{
        {{.pack_id = "probe.nonstring", .files = non_string_pack.get()}}};
    const auto non_string = LoadDialoguePack(non_string_layers, Selection("probe.nonstring"));
    REQUIRE_FALSE(non_string.has_value());
    CHECK(non_string.error().find("must be a string") != std::string::npos);

    const auto duplicate_pack = MemoryMount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kDuplicateLocale},
    });
    const std::array<DialoguePackLayer, 1> duplicate_layers{
        {{.pack_id = "probe.duplicate", .files = duplicate_pack.get()}}};
    const auto duplicate = LoadDialoguePack(duplicate_layers, Selection("probe.duplicate"));
    REQUIRE_FALSE(duplicate.has_value());
    CHECK(duplicate.error().find("duplicate localized key") != std::string::npos);
}

TEST_CASE("Dialogue preview starts only on request, writes on input and reloads transactionally on F6") {
    const auto pack_mount = PreviewPackMount();
    const std::array<DialoguePackLayer, 1> layers{{{.pack_id = kPreviewPackId, .files = pack_mount.get()}}};

    ScenarioState scenario{.scenario_id = 4, .variables = {10, 20, 30}};
    FlagStore flags;
    flags.words = {0x2u};
    const auto initial_world = Snapshot(scenario, flags);

    DialoguePreview preview(scenario, flags, 64u, "en");
    CHECK_FALSE(preview.Loaded());
    CHECK_FALSE(preview.Started());
    CHECK_FALSE(preview.Presenting());

    const auto chosen = preview.ChoosePack(layers, Selection(std::string(kPreviewPackId), "en"));
    REQUIRE_MESSAGE(chosen.has_value(), chosen.error());
    CHECK(preview.Loaded());
    CHECK_FALSE(preview.Started());
    CHECK_FALSE(preview.Presenting());
    CHECK_EQ(preview.PackId(), kPreviewPackId);
    CHECK_EQ(preview.Locale(), "en");
    CHECK(SameWorld(initial_world, Snapshot(scenario, flags)));
    CHECK_FALSE(preview.Tick(Press(sim::HostInputConfirm)));
    CHECK(SameWorld(initial_world, Snapshot(scenario, flags)));

    const auto wrong_pack = preview.Request({.pack_id = "other.pack"});
    REQUIRE_FALSE(wrong_pack.has_value());
    CHECK_FALSE(preview.Started());
    CHECK(SameWorld(initial_world, Snapshot(scenario, flags)));

    const auto started = preview.Request({.pack_id = kPreviewPackId});
    REQUIRE_MESSAGE(started.has_value(), started.error());
    CHECK(preview.Started());
    CHECK(preview.Presenting());
    CHECK_EQ(preview.Frame().node_id, "arrival");
    CHECK(preview.Frame().text_resolved);
    CHECK_EQ(preview.Frame().speaker, "Mira");
    CHECK_EQ(preview.Frame().text, kEnArrival);
    CHECK(SameWorld(initial_world, Snapshot(scenario, flags)));

    sim::RenderFrameOutput rendered;
    preview.Render(rendered, {}, 4.0f / 3.0f);
    CHECK(HasLabel(rendered, "Mira"));
    CHECK(HasLabel(rendered, "The campfire holds against the dark."));

    CHECK_FALSE(preview.Tick({}));
    CHECK(SameWorld(initial_world, Snapshot(scenario, flags)));
    REQUIRE(preview.Tick(Press(sim::HostInputConfirm)));
    CHECK_EQ(preview.Frame().node_id, "ask");
    CHECK_EQ(preview.Frame().text, kEnAsk);
    REQUIRE_EQ(preview.Frame().choices.size(), 2u);
    CHECK_EQ(preview.Frame().choices[0].id, "share");
    CHECK_EQ(preview.Frame().choices[0].state, DialogueChoiceState::Available);
    CHECK(SameWorld(initial_world, Snapshot(scenario, flags)));

    REQUIRE(preview.Tick(Press(sim::HostInputConfirm)));
    CHECK_EQ(preview.Frame().node_id, "blessing");
    CHECK_EQ(preview.Frame().text, kEnBlessing);
    CHECK_EQ(scenario.variables, std::vector<i32>{10, 22, 30});
    CHECK(flags.Test(9u));
    CHECK(flags.Test(1u));
    const auto after_choice = Snapshot(scenario, flags);

    const auto translated = preview.ChoosePack(layers, Selection(std::string(kPreviewPackId), "ja"));
    REQUIRE_MESSAGE(translated.has_value(), translated.error());
    CHECK_EQ(preview.Locale(), "ja");
    CHECK_EQ(preview.Cursor().story, "camp_hearth");
    CHECK_EQ(preview.Frame().node_id, "blessing");
    CHECK_EQ(preview.Frame().speaker, "ミラ");
    CHECK_EQ(preview.Frame().text, kJaBlessing);
    CHECK(SameWorld(after_choice, Snapshot(scenario, flags)));
    RenderFrameOutput ja_frame;
    preview.Render(ja_frame, {}, 4.0f / 3.0f);
    CHECK(HasLabel(ja_frame, "ミラ"));
    CHECK(HasLabel(ja_frame, kJaBlessing));
    std::vector<RenderImage> latin_art(std::to_underlying(UIArt::Latin) + 1u);
    auto& latin = latin_art[std::to_underlying(UIArt::Latin)];
    latin.width = 31u * 8u;
    latin.height = 3u * 12u;
    latin.rgba.assign(static_cast<usize>(latin.width) * latin.height * 4u, std::byte{0xFF});
    ApplyMenuFont(ja_frame, latin_art, 640u, 480u);
    CHECK(HasLabel(ja_frame, "ミラ"));
    CHECK(HasLabel(ja_frame, kJaBlessing));

    const auto other_pack = MemoryMount({
        {"dialogue.toml", kOtherStory},
        {"locales/en.toml", kOtherLocale},
    });
    const std::array<DialoguePackLayer, 1> other_layers{{{.pack_id = "probe.other", .files = other_pack.get()}}};
    const auto mismatched = preview.ChoosePack(other_layers, Selection("probe.other"));
    REQUIRE_FALSE(mismatched.has_value());
    CHECK(mismatched.error().find("cursor cannot resume") != std::string::npos);
    CHECK_EQ(preview.PackId(), kPreviewPackId);
    CHECK_EQ(preview.Locale(), "ja");
    CHECK_EQ(preview.Frame().node_id, "blessing");
    CHECK_EQ(preview.Frame().text, kJaBlessing);
    CHECK(SameWorld(after_choice, Snapshot(scenario, flags)));

    const auto invalid_pack = MemoryMount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kMissingLocale},
    });
    const std::array<DialoguePackLayer, 1> invalid_layers{{{.pack_id = "probe.invalid", .files = invalid_pack.get()}}};
    const auto rejected = preview.ChoosePack(invalid_layers, Selection("probe.invalid"));
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().find("probe.ending") != std::string::npos);
    CHECK_EQ(preview.PackId(), kPreviewPackId);
    CHECK_EQ(preview.Locale(), "ja");
    CHECK_EQ(preview.Frame().text, kJaBlessing);
    CHECK(SameWorld(after_choice, Snapshot(scenario, flags)));

    REQUIRE(preview.Tick(Press(sim::HostInputCancel)));
    CHECK_FALSE(preview.Presenting());
    CHECK(preview.Status() != DialogueStatus::Empty);
    const auto restarted = preview.Request({.pack_id = kPreviewPackId});
    REQUIRE_MESSAGE(restarted.has_value(), restarted.error());
    CHECK(preview.Presenting());
    CHECK_EQ(preview.Frame().node_id, "arrival");
    CHECK(SameWorld(after_choice, Snapshot(scenario, flags)));

    const auto disabled = preview.ChoosePack(layers, Selection(""));
    REQUIRE_MESSAGE(disabled.has_value(), disabled.error());
    CHECK_FALSE(preview.Loaded());
    CHECK_FALSE(preview.Started());
    CHECK_FALSE(preview.Presenting());
    CHECK(SameWorld(after_choice, Snapshot(scenario, flags)));
    CHECK(preview.Request({.pack_id = kPreviewPackId}).has_value() == false);
}

TEST_CASE("Dialogue preview installs prepared packs atomically and rejects incompatible replacements") {
    const auto mount = PreviewPackMount();
    const std::array<DialoguePackLayer, 1> layers{{{.pack_id = kPreviewPackId, .files = mount.get()}}};
    auto chosen = LoadDialoguePack(layers, Selection(std::string(kPreviewPackId), "en"));
    REQUIRE_MESSAGE(chosen.has_value(), chosen.error());

    ScenarioState scenario{.variables = {10, 20, 30}};
    FlagStore flags;
    DialoguePreview preview(scenario, flags, 64u, "en");
    CHECK(preview.Accepts(*chosen));
    REQUIRE_MESSAGE(preview.ChoosePack(std::move(*chosen)).has_value(), "prepared pack install failed");
    CHECK(preview.Loaded());
    CHECK_FALSE(preview.Started());
    REQUIRE(preview.Request({.pack_id = kPreviewPackId}).has_value());
    REQUIRE(preview.Tick(Press(sim::HostInputConfirm)));
    CHECK_EQ(preview.Cursor().node, "ask");
    const auto before = Snapshot(scenario, flags);

    auto same = LoadDialoguePack(layers, Selection(std::string(kPreviewPackId), "ja"));
    REQUIRE_MESSAGE(same.has_value(), same.error());
    CHECK(preview.Accepts(*same));
    REQUIRE_MESSAGE(preview.ChoosePack(std::move(*same)).has_value(), "active story reload failed");
    CHECK_EQ(preview.PackId(), kPreviewPackId);
    CHECK_EQ(preview.Locale(), "ja");
    CHECK_EQ(preview.Cursor().node, "ask");
    CHECK_EQ(preview.Frame().text, kJaAsk);
    CHECK(SameWorld(before, Snapshot(scenario, flags)));

    const auto other_pack = MemoryMount({
        {"dialogue.toml", kOtherStory},
        {"locales/en.toml", kOtherLocale},
    });
    const std::array<DialoguePackLayer, 1> other_layers{{{.pack_id = "probe.other", .files = other_pack.get()}}};
    auto other = LoadDialoguePack(other_layers, Selection("probe.other"));
    REQUIRE_MESSAGE(other.has_value(), other.error());
    CHECK_FALSE(preview.Accepts(*other));
    const auto rejected = preview.ChoosePack(std::move(*other));
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().find("cannot resume") != std::string::npos);
    CHECK_EQ(preview.PackId(), kPreviewPackId);
    CHECK_EQ(preview.Locale(), "ja");
    CHECK_EQ(preview.Frame().text, kJaAsk);
    CHECK(SameWorld(before, Snapshot(scenario, flags)));

    REQUIRE_MESSAGE(preview.clear().has_value(), "preview clear failed");
    CHECK_FALSE(preview.Loaded());
    CHECK_FALSE(preview.Started());
    CHECK_FALSE(preview.Presenting());
    CHECK(SameWorld(before, Snapshot(scenario, flags)));
}

TEST_CASE("Dialogue preview validates branch stories without writing until an explicit start request") {
    const auto branch_pack = MemoryMount({
        {"dialogue.toml", kBranchStory},
        {"locales/en.toml", kBranchLocale},
    });
    const std::array<DialoguePackLayer, 1> layers{{{.pack_id = "probe.branch", .files = branch_pack.get()}}};

    ScenarioState scenario{.variables = {1, 2}};
    FlagStore flags;
    const auto initial_world = Snapshot(scenario, flags);
    DialoguePreview preview(scenario, flags, 32u, "en");

    const auto chosen = preview.ChoosePack(layers, Selection("probe.branch"));
    REQUIRE_MESSAGE(chosen.has_value(), chosen.error());
    CHECK(preview.Loaded());
    CHECK_FALSE(preview.Started());
    CHECK_FALSE(preview.Presenting());
    CHECK(SameWorld(initial_world, Snapshot(scenario, flags)));

    const auto started = preview.Request({.pack_id = "probe.branch"});
    REQUIRE_MESSAGE(started.has_value(), started.error());
    CHECK(preview.Started());
    CHECK(flags.Test(7u));
    CHECK_EQ(scenario.variables, std::vector<i32>{99, 2});

    const auto second = preview.Request({.pack_id = "probe.branch"});
    REQUIRE_FALSE(second.has_value());
    CHECK(second.error().find("already open") != std::string::npos);
}

} // namespace
