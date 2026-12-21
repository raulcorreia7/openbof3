#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>
#include <bof3/ui_art.hpp>
#include <engine/sim/host_bridge.hpp>
#include <foundation/host/directory_mount.hpp>
#include <foundation/io/vfs.hpp>

#include "sys/dialogue/dialogue_pack.hpp"
#include "sys/dialogue/dialogue_preview.hpp"
#include "sys/flags.hpp"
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
using namespace engine::types;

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

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> bytes(text.size());
    std::ranges::transform(text, bytes.begin(),
                           [](char ch) { return static_cast<std::byte>(static_cast<unsigned char>(ch)); });
    return bytes;
}

std::shared_ptr<const foundation::io::mount>
memory_mount(std::initializer_list<std::pair<std::string_view, std::string_view>> files) {
    std::vector<foundation::io::named_bytes> entries;
    entries.reserve(files.size());
    for (const auto& [path, text] : files) entries.push_back({std::string(path), bytes_of(text)});
    auto made = foundation::io::make_memory_mount(std::move(entries));
    REQUIRE_MESSAGE(made.has_value(), "memory mount failed");
    return *made;
}

std::filesystem::path preview_pack_path() {
    return std::filesystem::path{__FILE__}.parent_path().parent_path() / "packs" / "dialogue_preview";
}

std::shared_ptr<const foundation::io::mount> preview_pack_mount() {
    auto mounted = foundation::host::make_directory_mount(preview_pack_path());
    REQUIRE_MESSAGE(mounted.has_value(), "dialogue preview pack directory mount failed");
    return *mounted;
}

engine::sim::InputSnapshot press(u32 key) noexcept {
    return {.pressed_mask = key};
}

struct WorldSnapshot {
    ScenarioState scenario;
    std::vector<u64> words;
};

WorldSnapshot snapshot(const ScenarioState& scenario, const FlagStore& flags) {
    return {scenario, flags.words};
}

bool same_world(const WorldSnapshot& lhs, const WorldSnapshot& rhs) {
    return lhs.scenario == rhs.scenario && lhs.words == rhs.words;
}

bool has_label(const engine::sim::RenderFrameOutput& frame, std::string_view text) {
    return std::ranges::any_of(frame.labels,
                               [text](const engine::sim::RenderLabel& label) { return label.text == text; });
}

DialoguePackSelection selection(std::string pack_id, std::string locale = "en") {
    return {.pack_id = std::move(pack_id), .locale = std::move(locale)};
}

TEST_CASE("Dialogue pack loader merges localized layers and validates keys without world access") {
    const auto story_pack = memory_mount({
        {"pack.toml", "[pack]\nid = \"probe.story\"\n"},
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kBaseLocale},
    });
    const auto locale_pack = memory_mount({
        {"pack.toml", "[pack]\nid = \"probe.locale\"\n"},
        {"locales/en.toml", kOverrideLocale},
    });
    const std::array<DialoguePackLayer, 2> layers{{
        {.pack_id = "probe.story", .files = story_pack.get()},
        {.pack_id = "probe.locale", .files = locale_pack.get()},
    }};

    const auto pack = load_dialogue_pack(layers, selection("probe.story"));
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

    const auto unselected = load_dialogue_pack(layers, selection("probe.missing"));
    REQUIRE_FALSE(unselected.has_value());
    CHECK(unselected.error().find("not selected") != std::string::npos);

    const auto bad_locale = load_dialogue_pack(layers, selection("probe.story", "../en"));
    REQUIRE_FALSE(bad_locale.has_value());
    CHECK(bad_locale.error().find("invalid dialogue locale") != std::string::npos);

    const auto no_story = memory_mount({
        {"pack.toml", "[pack]\nid = \"probe.empty\"\n"},
        {"locales/en.toml", kBaseLocale},
    });
    const std::array<DialoguePackLayer, 1> no_story_layers{{{.pack_id = "probe.empty", .files = no_story.get()}}};
    const auto missing_story = load_dialogue_pack(no_story_layers, selection("probe.empty"));
    REQUIRE_FALSE(missing_story.has_value());
    CHECK(missing_story.error().find("dialogue.toml") != std::string::npos);

    const auto no_locale = memory_mount({{"dialogue.toml", kProbeStory}});
    const std::array<DialoguePackLayer, 1> no_locale_layers{{{.pack_id = "probe.nolocale", .files = no_locale.get()}}};
    const auto missing_locale = load_dialogue_pack(no_locale_layers, selection("probe.nolocale"));
    REQUIRE_FALSE(missing_locale.has_value());
    CHECK(missing_locale.error().find("locales/en.toml") != std::string::npos);

    const auto missing_key_pack = memory_mount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kMissingLocale},
    });
    const std::array<DialoguePackLayer, 1> missing_key_layers{
        {{.pack_id = "probe.missingkey", .files = missing_key_pack.get()}}};
    const auto missing_key = load_dialogue_pack(missing_key_layers, selection("probe.missingkey"));
    REQUIRE_FALSE(missing_key.has_value());
    CHECK(missing_key.error().find("probe.ending") != std::string::npos);
    CHECK(missing_key.error().find("done") != std::string::npos);

    const auto non_string_pack = memory_mount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kNonStringLocale},
    });
    const std::array<DialoguePackLayer, 1> non_string_layers{
        {{.pack_id = "probe.nonstring", .files = non_string_pack.get()}}};
    const auto non_string = load_dialogue_pack(non_string_layers, selection("probe.nonstring"));
    REQUIRE_FALSE(non_string.has_value());
    CHECK(non_string.error().find("must be a string") != std::string::npos);

    const auto duplicate_pack = memory_mount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kDuplicateLocale},
    });
    const std::array<DialoguePackLayer, 1> duplicate_layers{
        {{.pack_id = "probe.duplicate", .files = duplicate_pack.get()}}};
    const auto duplicate = load_dialogue_pack(duplicate_layers, selection("probe.duplicate"));
    REQUIRE_FALSE(duplicate.has_value());
    CHECK(duplicate.error().find("duplicate localized key") != std::string::npos);
}

TEST_CASE("Dialogue preview starts only on request, writes on input and reloads transactionally on F6") {
    const auto pack_mount = preview_pack_mount();
    const std::array<DialoguePackLayer, 1> layers{{{.pack_id = kPreviewPackId, .files = pack_mount.get()}}};

    ScenarioState scenario{.scenario_id = 4, .variables = {10, 20, 30}};
    FlagStore flags;
    flags.words = {0x2u};
    const auto initial_world = snapshot(scenario, flags);

    DialoguePreview preview(scenario, flags, 64u, "en");
    CHECK_FALSE(preview.loaded());
    CHECK_FALSE(preview.started());
    CHECK_FALSE(preview.presenting());

    const auto chosen = preview.choose_pack(layers, selection(std::string(kPreviewPackId), "en"));
    REQUIRE_MESSAGE(chosen.has_value(), chosen.error());
    CHECK(preview.loaded());
    CHECK_FALSE(preview.started());
    CHECK_FALSE(preview.presenting());
    CHECK_EQ(preview.pack_id(), kPreviewPackId);
    CHECK_EQ(preview.locale(), "en");
    CHECK(same_world(initial_world, snapshot(scenario, flags)));
    CHECK_FALSE(preview.tick(press(engine::sim::HostInputConfirm)));
    CHECK(same_world(initial_world, snapshot(scenario, flags)));

    const auto wrong_pack = preview.request({.pack_id = "other.pack"});
    REQUIRE_FALSE(wrong_pack.has_value());
    CHECK_FALSE(preview.started());
    CHECK(same_world(initial_world, snapshot(scenario, flags)));

    const auto started = preview.request({.pack_id = kPreviewPackId});
    REQUIRE_MESSAGE(started.has_value(), started.error());
    CHECK(preview.started());
    CHECK(preview.presenting());
    CHECK_EQ(preview.frame().node_id, "arrival");
    CHECK(preview.frame().text_resolved);
    CHECK_EQ(preview.frame().speaker, "Mira");
    CHECK_EQ(preview.frame().text, kEnArrival);
    CHECK(same_world(initial_world, snapshot(scenario, flags)));

    engine::sim::RenderFrameOutput rendered;
    preview.render(rendered, {}, 4.0f / 3.0f);
    CHECK(has_label(rendered, "Mira"));
    CHECK(has_label(rendered, "The campfire holds against the dark."));

    CHECK_FALSE(preview.tick({}));
    CHECK(same_world(initial_world, snapshot(scenario, flags)));
    REQUIRE(preview.tick(press(engine::sim::HostInputConfirm)));
    CHECK_EQ(preview.frame().node_id, "ask");
    CHECK_EQ(preview.frame().text, kEnAsk);
    REQUIRE_EQ(preview.frame().choices.size(), 2u);
    CHECK_EQ(preview.frame().choices[0].id, "share");
    CHECK_EQ(preview.frame().choices[0].state, DialogueChoiceState::Available);
    CHECK(same_world(initial_world, snapshot(scenario, flags)));

    REQUIRE(preview.tick(press(engine::sim::HostInputConfirm)));
    CHECK_EQ(preview.frame().node_id, "blessing");
    CHECK_EQ(preview.frame().text, kEnBlessing);
    CHECK_EQ(scenario.variables, std::vector<i32>{10, 22, 30});
    CHECK(flags.test(9u));
    CHECK(flags.test(1u));
    const auto after_choice = snapshot(scenario, flags);

    const auto translated = preview.choose_pack(layers, selection(std::string(kPreviewPackId), "ja"));
    REQUIRE_MESSAGE(translated.has_value(), translated.error());
    CHECK_EQ(preview.locale(), "ja");
    CHECK_EQ(preview.cursor().story, "camp_hearth");
    CHECK_EQ(preview.frame().node_id, "blessing");
    CHECK_EQ(preview.frame().speaker, "ミラ");
    CHECK_EQ(preview.frame().text, kJaBlessing);
    CHECK(same_world(after_choice, snapshot(scenario, flags)));
    RenderFrameOutput ja_frame;
    preview.render(ja_frame, {}, 4.0f / 3.0f);
    CHECK(has_label(ja_frame, "ミラ"));
    CHECK(has_label(ja_frame, kJaBlessing));
    std::vector<RenderImage> latin_art(std::to_underlying(UiArt::Latin) + 1u);
    auto& latin = latin_art[std::to_underlying(UiArt::Latin)];
    latin.width = 31u * 8u;
    latin.height = 3u * 12u;
    latin.rgba.assign(static_cast<usize>(latin.width) * latin.height * 4u, std::byte{0xFF});
    apply_menu_font(ja_frame, latin_art, 640u, 480u);
    CHECK(has_label(ja_frame, "ミラ"));
    CHECK(has_label(ja_frame, kJaBlessing));

    const auto other_pack = memory_mount({
        {"dialogue.toml", kOtherStory},
        {"locales/en.toml", kOtherLocale},
    });
    const std::array<DialoguePackLayer, 1> other_layers{{{.pack_id = "probe.other", .files = other_pack.get()}}};
    const auto mismatched = preview.choose_pack(other_layers, selection("probe.other"));
    REQUIRE_FALSE(mismatched.has_value());
    CHECK(mismatched.error().find("cursor cannot resume") != std::string::npos);
    CHECK_EQ(preview.pack_id(), kPreviewPackId);
    CHECK_EQ(preview.locale(), "ja");
    CHECK_EQ(preview.frame().node_id, "blessing");
    CHECK_EQ(preview.frame().text, kJaBlessing);
    CHECK(same_world(after_choice, snapshot(scenario, flags)));

    const auto invalid_pack = memory_mount({
        {"dialogue.toml", kProbeStory},
        {"locales/en.toml", kMissingLocale},
    });
    const std::array<DialoguePackLayer, 1> invalid_layers{{{.pack_id = "probe.invalid", .files = invalid_pack.get()}}};
    const auto rejected = preview.choose_pack(invalid_layers, selection("probe.invalid"));
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().find("probe.ending") != std::string::npos);
    CHECK_EQ(preview.pack_id(), kPreviewPackId);
    CHECK_EQ(preview.locale(), "ja");
    CHECK_EQ(preview.frame().text, kJaBlessing);
    CHECK(same_world(after_choice, snapshot(scenario, flags)));

    REQUIRE(preview.tick(press(engine::sim::HostInputCancel)));
    CHECK_FALSE(preview.presenting());
    CHECK(preview.status() != DialogueStatus::Empty);
    const auto restarted = preview.request({.pack_id = kPreviewPackId});
    REQUIRE_MESSAGE(restarted.has_value(), restarted.error());
    CHECK(preview.presenting());
    CHECK_EQ(preview.frame().node_id, "arrival");
    CHECK(same_world(after_choice, snapshot(scenario, flags)));

    const auto disabled = preview.choose_pack(layers, selection(""));
    REQUIRE_MESSAGE(disabled.has_value(), disabled.error());
    CHECK_FALSE(preview.loaded());
    CHECK_FALSE(preview.started());
    CHECK_FALSE(preview.presenting());
    CHECK(same_world(after_choice, snapshot(scenario, flags)));
    CHECK(preview.request({.pack_id = kPreviewPackId}).has_value() == false);
}

TEST_CASE("Dialogue preview installs prepared packs atomically and rejects incompatible replacements") {
    const auto mount = preview_pack_mount();
    const std::array<DialoguePackLayer, 1> layers{{{.pack_id = kPreviewPackId, .files = mount.get()}}};
    auto chosen = load_dialogue_pack(layers, selection(std::string(kPreviewPackId), "en"));
    REQUIRE_MESSAGE(chosen.has_value(), chosen.error());

    ScenarioState scenario{.variables = {10, 20, 30}};
    FlagStore flags;
    DialoguePreview preview(scenario, flags, 64u, "en");
    CHECK(preview.accepts(*chosen));
    REQUIRE_MESSAGE(preview.choose_pack(std::move(*chosen)).has_value(), "prepared pack install failed");
    CHECK(preview.loaded());
    CHECK_FALSE(preview.started());
    REQUIRE(preview.request({.pack_id = kPreviewPackId}).has_value());
    REQUIRE(preview.tick(press(engine::sim::HostInputConfirm)));
    CHECK_EQ(preview.cursor().node, "ask");
    const auto before = snapshot(scenario, flags);

    auto same = load_dialogue_pack(layers, selection(std::string(kPreviewPackId), "ja"));
    REQUIRE_MESSAGE(same.has_value(), same.error());
    CHECK(preview.accepts(*same));
    REQUIRE_MESSAGE(preview.choose_pack(std::move(*same)).has_value(), "active story reload failed");
    CHECK_EQ(preview.pack_id(), kPreviewPackId);
    CHECK_EQ(preview.locale(), "ja");
    CHECK_EQ(preview.cursor().node, "ask");
    CHECK_EQ(preview.frame().text, kJaAsk);
    CHECK(same_world(before, snapshot(scenario, flags)));

    const auto other_pack = memory_mount({
        {"dialogue.toml", kOtherStory},
        {"locales/en.toml", kOtherLocale},
    });
    const std::array<DialoguePackLayer, 1> other_layers{{{.pack_id = "probe.other", .files = other_pack.get()}}};
    auto other = load_dialogue_pack(other_layers, selection("probe.other"));
    REQUIRE_MESSAGE(other.has_value(), other.error());
    CHECK_FALSE(preview.accepts(*other));
    const auto rejected = preview.choose_pack(std::move(*other));
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().find("cannot resume") != std::string::npos);
    CHECK_EQ(preview.pack_id(), kPreviewPackId);
    CHECK_EQ(preview.locale(), "ja");
    CHECK_EQ(preview.frame().text, kJaAsk);
    CHECK(same_world(before, snapshot(scenario, flags)));

    REQUIRE_MESSAGE(preview.clear().has_value(), "preview clear failed");
    CHECK_FALSE(preview.loaded());
    CHECK_FALSE(preview.started());
    CHECK_FALSE(preview.presenting());
    CHECK(same_world(before, snapshot(scenario, flags)));
}

TEST_CASE("Dialogue preview validates branch stories without writing until an explicit start request") {
    const auto branch_pack = memory_mount({
        {"dialogue.toml", kBranchStory},
        {"locales/en.toml", kBranchLocale},
    });
    const std::array<DialoguePackLayer, 1> layers{{{.pack_id = "probe.branch", .files = branch_pack.get()}}};

    ScenarioState scenario{.variables = {1, 2}};
    FlagStore flags;
    const auto initial_world = snapshot(scenario, flags);
    DialoguePreview preview(scenario, flags, 32u, "en");

    const auto chosen = preview.choose_pack(layers, selection("probe.branch"));
    REQUIRE_MESSAGE(chosen.has_value(), chosen.error());
    CHECK(preview.loaded());
    CHECK_FALSE(preview.started());
    CHECK_FALSE(preview.presenting());
    CHECK(same_world(initial_world, snapshot(scenario, flags)));

    const auto started = preview.request({.pack_id = "probe.branch"});
    REQUIRE_MESSAGE(started.has_value(), started.error());
    CHECK(preview.started());
    CHECK(flags.test(7u));
    CHECK_EQ(scenario.variables, std::vector<i32>{99, 2});

    const auto second = preview.request({.pack_id = "probe.branch"});
    REQUIRE_FALSE(second.has_value());
    CHECK(second.error().find("already open") != std::string::npos);
}

} // namespace
