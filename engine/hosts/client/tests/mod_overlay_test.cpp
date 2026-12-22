#include <engine/base/paths/utf8.hpp>
#include <engine/client/mod_storage.hpp>
#include <engine/client/platform.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/world.hpp>

#include "../mod_overlay.hpp"

#include <algorithm>
#include <cstddef>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

using namespace client;
using namespace core;
using namespace sim;
using namespace core;
using core::PathFromUtf8;

namespace fs = std::filesystem;

const byte kEmptyByte{0};

ByteSpan SpanOf(const std::vector<byte>& values) {
    if (values.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{values.data(), values.size()};
}

ModOptions BuildOrFail(LuauHost& host, Span<const Str> packs, Span<const ModSetting> restored = {}) {
    auto built = ModOptions::Build(host, packs, restored);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    return std::move(*built);
}

InputSnapshot Pressed(u32 mask) {
    InputSnapshot input;
    input.pressed_mask = mask;
    input.held_mask = mask;
    return input;
}

bool HandlePressed(ModOverlay& overlay, u32 mask, ModOptions& options) {
    InputSnapshot input = Pressed(mask);
    input.move_x = 0.5f;
    input.move_y = -0.5f;
    const bool open = overlay.HandleInput(input, options);
    CHECK(input.held_mask == HostInputNone);
    CHECK(input.pressed_mask == HostInputNone);
    CHECK(input.move_x == 0.0f);
    CHECK(input.move_y == 0.0f);
    return open;
}

const RenderLabel* FindLabel(const RenderFrameOutput& frame, StrView text) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text == text) return &label;
    }
    return nullptr;
}

Str ReadDisk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void WriteDisk(const fs::path& path, StrView content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void WriteState(const fs::path& path, const ModStateSnapshot& state) {
    const std::vector<byte> bytes = EncodeModState(state);
    Str text(bytes.size(), '\0');
    for (usize index = 0; index < bytes.size(); ++index) text[index] = std::to_integer<char>(bytes[index]);
    WriteDisk(path, text);
}

ModStateSnapshot LoadState(const fs::path& path) {
    auto store = ModProfileStore::Open(path);
    REQUIRE(store.has_value());
    auto loaded = store->Load();
    REQUIRE(loaded.has_value());
    return *loaded;
}

usize EntriesOnDisk(const fs::path& directory) {
    if (!fs::exists(directory)) return 0u;
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void TestLoadAndCommit(const fs::path& root) {
    const fs::path directory = root / "profile";
    const fs::path profile = directory / "mods.bin";
    ModStateSnapshot seed;
    const std::vector<byte> blob{byte{0x01}, byte{0x02}, byte{0x03}};
    seed.saves.Set("mod", SpanOf(blob));
    seed.settings = {ModSetting{"mod", "boost", 1}, ModSetting{"other", "keep", 7}};
    WriteState(profile, seed);

    ModOverlay overlay;
    overlay.LoadProfile(directory.string());
    CHECK(overlay.ProfileOk());
    CHECK(overlay.InitialState() == seed);

    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("mod", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
        ui.slider { id = "power", label = "Power", min = 1, max = 10, default = 2 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"mod"};
    ModOptions options = BuildOrFail(host, packs, seed.settings);
    REQUIRE(options.Rows().size() == 2u);
    CHECK(options.Rows()[0].value == 1);
    CHECK(options.Rows()[1].value == 2);

    overlay.Open();
    CHECK(overlay.IsOpen());
    RenderFrameOutput frame;
    RenderQuad2D base_quad;
    base_quad.layer = 5u;
    frame.quads.push_back(base_quad);
    RenderLabel base_label{};
    base_label.text = "base";
    base_label.layer = 5u;
    frame.labels.push_back(std::move(base_label));

    overlay.Draw(frame, options, 1280u, 720u);
    CHECK(FindLabel(frame, "base") != nullptr);
    CHECK(FindLabel(frame, "Power") != nullptr);
    CHECK(frame.labels.size() > 1u);
    CHECK(frame.quads.size() > 1u);

    CHECK(HandlePressed(overlay, HostInputDown, options));
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(HandlePressed(overlay, HostInputLeft, options));
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(options.Rows()[1].value == 1);

    const ModStateSnapshot saved = LoadState(profile);
    CHECK(saved.saves.blobs == seed.saves.blobs);
    CHECK(std::ranges::find(saved.settings, ModSetting{"mod", "power", 1}) != saved.settings.end());
    CHECK(std::ranges::find(saved.settings, ModSetting{"other", "keep", 7}) != saved.settings.end());
    CHECK(saved.settings.size() == 3u);
    CHECK(EntriesOnDisk(directory) == 1u);

    overlay.Reclaim(frame);
    CHECK(frame.labels.size() == 1u);
    CHECK(frame.labels.front().text == "base");
    CHECK(frame.quads.size() == 1u);

    overlay.Close();
    InputSnapshot closed = Pressed(HostInputUp);
    CHECK_FALSE(overlay.HandleInput(closed, options));
    CHECK(closed.pressed_mask == HostInputUp);
    CHECK(closed.held_mask == HostInputUp);
}

void TestCorruptProfileUntouched(const fs::path& root) {
    const fs::path directory = root / "corrupt";
    const fs::path profile = directory / "mods.bin";
    const Str corrupt = "MODS\xff\xff\xff\xffnot a valid profile";
    WriteDisk(profile, corrupt);
    const Str before = ReadDisk(profile);

    ModOverlay overlay;
    overlay.LoadProfile(directory.string());
    CHECK_FALSE(overlay.ProfileOk());
    CHECK(overlay.InitialState() == ModStateSnapshot{});

    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("mod", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
    )luau")
                .has_value());
    const std::vector<Str> packs{"mod"};
    ModOptions options = BuildOrFail(host, packs);
    overlay.Open();
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(HandlePressed(overlay, HostInputLeft, options));
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(options.Rows()[0].value == 0);
    CHECK(ReadDisk(profile) == before);
    CHECK(EntriesOnDisk(directory) == 1u);

    const fs::path late_directory = root / "late";
    const fs::path late_profile = late_directory / "mods.bin";
    ModStateSnapshot seed;
    seed.settings = {ModSetting{"mod", "boost", 1}};
    WriteState(late_profile, seed);
    ModOverlay late;
    late.LoadProfile(late_directory.string());
    CHECK(late.ProfileOk());
    WriteDisk(late_profile, corrupt);

    SimWorld late_world;
    LuauHost late_host{late_world};
    REQUIRE(late_host
                .EvalModChunk("mod", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
    )luau")
                .has_value());
    ModOptions late_options = BuildOrFail(late_host, packs, seed.settings);
    late.Open();
    CHECK(HandlePressed(late, HostInputConfirm, late_options));
    CHECK(HandlePressed(late, HostInputLeft, late_options));
    CHECK(HandlePressed(late, HostInputConfirm, late_options));
    CHECK(late_options.Rows()[0].value == 0);
    CHECK(ReadDisk(late_profile) == corrupt);
    CHECK(EntriesOnDisk(late_directory) == 1u);
}

void TestPagesReloadAndSync() {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("mod", "ui", R"luau(
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics",
                    choices = { "Normal", "Focus" }, default = 1 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"mod"};
    ModOptions options = BuildOrFail(host, packs);

    ModOverlay overlay;
    overlay.Open();
    RenderFrameOutput frame;
    overlay.Draw(frame, options, 1280u, 720u);
    CHECK(FindLabel(frame, "Tactics") != nullptr);
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    overlay.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.Draw(frame, options, 1280u, 720u);
    CHECK(FindLabel(frame, "Stance") != nullptr);
    CHECK(FindLabel(frame, "Normal") != nullptr);

    overlay.Invalidate();
    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .EvalModChunk("mod", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement", default = false }
    )luau")
                .has_value());
    ModOptions replaced = BuildOrFail(reload_host, packs);
    overlay.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.Draw(frame, replaced, 1280u, 720u);
    CHECK(FindLabel(frame, "Replacement") != nullptr);
    CHECK(FindLabel(frame, "Stance") == nullptr);

    overlay.Sync(&replaced);
    CHECK(overlay.IsOpen());
    overlay.Sync(nullptr);
    CHECK_FALSE(overlay.IsOpen());
}

TEST_CASE("mod_overlay: profile state, modal input, saving, and drawer lifecycle") {
    fixtures::TemporaryDirectory temporary;
    TestLoadAndCommit(temporary.Path());
    TestCorruptProfileUntouched(temporary.Path());
    TestPagesReloadAndSync();
}

TEST_CASE("mod_overlay: invalidate resets drafts/navigation and close then reload starts fresh") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
        ui.slider { id = "power", label = "Power", min = 1, max = 10, default = 4 }
        ui.submenu { id = "tactics", label = "Tactics" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = BuildOrFail(host, packs);

    ModOverlay overlay;
    overlay.Open();
    RenderFrameOutput frame;
    CHECK(HandlePressed(overlay, HostInputDown, options));
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(HandlePressed(overlay, HostInputLeft, options));
    overlay.Draw(frame, options, 1280u, 720u);
    CHECK(FindLabel(frame, "< 3 >") != nullptr);
    CHECK(options.Rows()[1].value == 4);

    // F7/rebind reset discards drafts and page navigation while leaving the menu open.
    overlay.Reclaim(frame);
    overlay.Invalidate();
    CHECK(overlay.IsOpen());
    frame.quads.clear();
    frame.labels.clear();
    overlay.Draw(frame, options, 1280u, 720u);
    CHECK(FindLabel(frame, "< 3 >") == nullptr);
    CHECK(FindLabel(frame, "4") != nullptr);
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(HandlePressed(overlay, HostInputLeft, options));
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(options.Rows()[0].value == 0);
    CHECK(options.Rows()[1].value == 4);

    // F6 closes cleanly, dropping the page and draft before a replacement options load.
    CHECK(HandlePressed(overlay, HostInputDown, options));
    CHECK(HandlePressed(overlay, HostInputConfirm, options));
    CHECK(HandlePressed(overlay, HostInputLeft, options));
    overlay.Reclaim(frame);
    overlay.Close();
    CHECK_FALSE(overlay.IsOpen());
    InputSnapshot ignored = Pressed(HostInputConfirm);
    CHECK_FALSE(overlay.HandleInput(ignored, options));
    CHECK(ignored.pressed_mask == HostInputConfirm);
    CHECK(ignored.held_mask == HostInputConfirm);
    CHECK(options.Rows()[1].value == 4);

    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .EvalModChunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement", default = false }
    )luau")
                .has_value());
    ModOptions replaced = BuildOrFail(reload_host, packs);
    frame.quads.clear();
    frame.labels.clear();
    overlay.Open();
    overlay.Draw(frame, replaced, 1280u, 720u);
    CHECK(FindLabel(frame, "Replacement") != nullptr);
    CHECK(FindLabel(frame, "Boost") == nullptr);
    CHECK(FindLabel(frame, "< 3 >") == nullptr);
    CHECK(HandlePressed(overlay, HostInputConfirm, replaced));
    CHECK(HandlePressed(overlay, HostInputRight, replaced));
    CHECK(HandlePressed(overlay, HostInputConfirm, replaced));
    CHECK(replaced.Rows()[0].value == 1);
}

TEST_CASE("mod_overlay: sync drops drafts when the borrowed options instance changes") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.EvalModChunk("m", "ui", R"luau(
        ui.slider { id = "power", label = "Power", min = 1, max = 10, default = 4 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions first = BuildOrFail(host, packs);
    ModOptions second = BuildOrFail(host, packs);

    ModOverlay overlay;
    overlay.Open();
    overlay.Sync(&first);
    CHECK(HandlePressed(overlay, HostInputConfirm, first));
    CHECK(HandlePressed(overlay, HostInputLeft, first));
    RenderFrameOutput frame;
    overlay.Draw(frame, first, 1280u, 720u);
    CHECK(FindLabel(frame, "< 3 >") != nullptr);

    overlay.Sync(&first);
    overlay.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.Draw(frame, first, 1280u, 720u);
    CHECK(FindLabel(frame, "< 3 >") != nullptr);

    overlay.Reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.Sync(&second);
    CHECK(overlay.IsOpen());
    overlay.Draw(frame, second, 1280u, 720u);
    CHECK(FindLabel(frame, "< 3 >") == nullptr);
    CHECK(FindLabel(frame, "4") != nullptr);
    CHECK(HandlePressed(overlay, HostInputConfirm, second));
    CHECK(second.Rows()[0].value == 4);
}

TEST_CASE("mod_overlay: modal edges stay out of gameplay and reload still reaches the game") {
    SimWorld world;
    LuauHost host{world};
    const std::vector<Str> packs{"m"};
    auto empty = BuildOrFail(host, packs);
    ModOverlay overlay;
    InputSnapshot input{};
    input.pressed_mask = InputKeyMods | InputKeyConfirm;
    CHECK_FALSE(overlay.Consume(input, &empty));
    CHECK_FALSE(overlay.IsOpen());
    CHECK(input.pressed_mask == HostInputConfirm);
    REQUIRE(host.EvalModChunk("m", "ui", R"(ui.toggle {id="enabled",label="Enabled",default=true})"));
    auto options = BuildOrFail(host, packs);
    input.pressed_mask |= InputKeyMods;
    REQUIRE(overlay.Consume(input, &options));
    CHECK(overlay.IsOpen());
    CHECK(input.pressed_mask == 0);
    input.pressed_mask = HostInputCancel;
    REQUIRE(overlay.Consume(input, &options));
    CHECK_FALSE(overlay.IsOpen());
    CHECK(input.pressed_mask == 0);
    input.pressed_mask = InputKeyMods;
    REQUIRE(overlay.Consume(input, &options));
    input.held_mask = HostInputRight;
    input.pressed_mask = InputKeyReload | InputKeyConfirm;
    CHECK_FALSE(overlay.Consume(input, &options));
    CHECK_FALSE(overlay.IsOpen());
    CHECK(input.held_mask == 0);
    CHECK(input.pressed_mask == InputKeyReload);
}

TEST_CASE("mod_overlay: F10 opens the mods overlay while save and reload bindings stay exact") {
    InputActionMap map;
    CHECK(InputKeyMods == (1u << 29u));
    CHECK((InputKeyMods & (InputKeySave | InputKeyReload | InputKeyReloadGame | InputKeyShare | InputKeyLoad |
                           InputKeyScreenshot)) == 0u);
    CHECK(map.ActionName(InputKeyMods) == "mods");
    CHECK(map.ActionMaskForKey(62u) == InputKeySave);
    CHECK(map.ActionMaskForKey(63u) == InputKeyReload);
    CHECK(map.ActionMaskForKey(64u) == InputKeyReloadGame);
    CHECK(map.ActionMaskForKey(67u) == InputKeyMods);
    for (const auto& [sc, bit] : map.KeyBindings()) {
        if (sc == 67u) CHECK(bit == InputKeyMods);
    }

    const Str toml = map.SerializeToml();
    InputActionMap restored;
    REQUIRE(restored.LoadToml(toml));
    CHECK(restored.ActionMaskForKey(62u) == InputKeySave);
    CHECK(restored.ActionMaskForKey(63u) == InputKeyReload);
    CHECK(restored.ActionMaskForKey(64u) == InputKeyReloadGame);
    CHECK(restored.ActionMaskForKey(67u) == InputKeyMods);
}

} // namespace
