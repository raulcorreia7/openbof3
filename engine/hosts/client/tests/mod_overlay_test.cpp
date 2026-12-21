#include <engine/client/mod_storage.hpp>
#include <engine/client/platform.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/world.hpp>
#include <foundation/paths/utf8.hpp>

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

using namespace engine::client;
using namespace engine::core;
using namespace engine::sim;
using namespace engine::types;
using foundation::paths::path_from_utf8;

namespace fs = std::filesystem;

const byte kEmptyByte{0};

ByteSpan span_of(const std::vector<byte>& values) {
    if (values.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{values.data(), values.size()};
}

ModOptions build_or_fail(LuauHost& host, Span<const Str> packs, Span<const ModSetting> restored = {}) {
    auto built = ModOptions::build(host, packs, restored);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message.c_str()));
    return std::move(*built);
}

InputSnapshot pressed(u32 mask) {
    InputSnapshot input;
    input.pressed_mask = mask;
    input.held_mask = mask;
    return input;
}

bool handle_pressed(ModOverlay& overlay, u32 mask, ModOptions& options) {
    InputSnapshot input = pressed(mask);
    input.move_x = 0.5f;
    input.move_y = -0.5f;
    const bool open = overlay.handle_input(input, options);
    CHECK(input.held_mask == HostInputNone);
    CHECK(input.pressed_mask == HostInputNone);
    CHECK(input.move_x == 0.0f);
    CHECK(input.move_y == 0.0f);
    return open;
}

const RenderLabel* find_label(const RenderFrameOutput& frame, StrView text) {
    for (const RenderLabel& label : frame.labels) {
        if (label.text == text) return &label;
    }
    return nullptr;
}

Str read_disk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_disk(const fs::path& path, StrView content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void write_state(const fs::path& path, const ModStateSnapshot& state) {
    const std::vector<byte> bytes = encode_mod_state(state);
    Str text(bytes.size(), '\0');
    for (usize index = 0; index < bytes.size(); ++index) text[index] = std::to_integer<char>(bytes[index]);
    write_disk(path, text);
}

ModStateSnapshot load_state(const fs::path& path) {
    auto store = ModProfileStore::open(path);
    REQUIRE(store.has_value());
    auto loaded = store->load();
    REQUIRE(loaded.has_value());
    return *loaded;
}

usize entries_on_disk(const fs::path& directory) {
    if (!fs::exists(directory)) return 0u;
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void test_load_and_commit(const fs::path& root) {
    const fs::path directory = root / "profile";
    const fs::path profile = directory / "mods.bin";
    ModStateSnapshot seed;
    const std::vector<byte> blob{byte{0x01}, byte{0x02}, byte{0x03}};
    seed.saves.set("mod", span_of(blob));
    seed.settings = {ModSetting{"mod", "boost", 1}, ModSetting{"other", "keep", 7}};
    write_state(profile, seed);

    ModOverlay overlay;
    overlay.load_profile(directory.string());
    CHECK(overlay.profile_ok());
    CHECK(overlay.initial_state() == seed);

    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("mod", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
        ui.slider { id = "power", label = "Power", min = 1, max = 10, default = 2 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"mod"};
    ModOptions options = build_or_fail(host, packs, seed.settings);
    REQUIRE(options.rows().size() == 2u);
    CHECK(options.rows()[0].value == 1);
    CHECK(options.rows()[1].value == 2);

    overlay.open();
    CHECK(overlay.is_open());
    RenderFrameOutput frame;
    RenderQuad2D base_quad;
    base_quad.layer = 5u;
    frame.quads.push_back(base_quad);
    RenderLabel base_label{};
    base_label.text = "base";
    base_label.layer = 5u;
    frame.labels.push_back(std::move(base_label));

    overlay.draw(frame, options, 1280u, 720u);
    CHECK(find_label(frame, "base") != nullptr);
    CHECK(find_label(frame, "Power") != nullptr);
    CHECK(frame.labels.size() > 1u);
    CHECK(frame.quads.size() > 1u);

    CHECK(handle_pressed(overlay, HostInputDown, options));
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(handle_pressed(overlay, HostInputLeft, options));
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(options.rows()[1].value == 1);

    const ModStateSnapshot saved = load_state(profile);
    CHECK(saved.saves.blobs == seed.saves.blobs);
    CHECK(std::ranges::find(saved.settings, ModSetting{"mod", "power", 1}) != saved.settings.end());
    CHECK(std::ranges::find(saved.settings, ModSetting{"other", "keep", 7}) != saved.settings.end());
    CHECK(saved.settings.size() == 3u);
    CHECK(entries_on_disk(directory) == 1u);

    overlay.reclaim(frame);
    CHECK(frame.labels.size() == 1u);
    CHECK(frame.labels.front().text == "base");
    CHECK(frame.quads.size() == 1u);

    overlay.close();
    InputSnapshot closed = pressed(HostInputUp);
    CHECK_FALSE(overlay.handle_input(closed, options));
    CHECK(closed.pressed_mask == HostInputUp);
    CHECK(closed.held_mask == HostInputUp);
}

void test_corrupt_profile_untouched(const fs::path& root) {
    const fs::path directory = root / "corrupt";
    const fs::path profile = directory / "mods.bin";
    const Str corrupt = "MODS\xff\xff\xff\xffnot a valid profile";
    write_disk(profile, corrupt);
    const Str before = read_disk(profile);

    ModOverlay overlay;
    overlay.load_profile(directory.string());
    CHECK_FALSE(overlay.profile_ok());
    CHECK(overlay.initial_state() == ModStateSnapshot{});

    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("mod", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
    )luau")
                .has_value());
    const std::vector<Str> packs{"mod"};
    ModOptions options = build_or_fail(host, packs);
    overlay.open();
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(handle_pressed(overlay, HostInputLeft, options));
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(options.rows()[0].value == 0);
    CHECK(read_disk(profile) == before);
    CHECK(entries_on_disk(directory) == 1u);

    const fs::path late_directory = root / "late";
    const fs::path late_profile = late_directory / "mods.bin";
    ModStateSnapshot seed;
    seed.settings = {ModSetting{"mod", "boost", 1}};
    write_state(late_profile, seed);
    ModOverlay late;
    late.load_profile(late_directory.string());
    CHECK(late.profile_ok());
    write_disk(late_profile, corrupt);

    SimWorld late_world;
    LuauHost late_host{late_world};
    REQUIRE(late_host
                .eval_mod_chunk("mod", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
    )luau")
                .has_value());
    ModOptions late_options = build_or_fail(late_host, packs, seed.settings);
    late.open();
    CHECK(handle_pressed(late, HostInputConfirm, late_options));
    CHECK(handle_pressed(late, HostInputLeft, late_options));
    CHECK(handle_pressed(late, HostInputConfirm, late_options));
    CHECK(late_options.rows()[0].value == 0);
    CHECK(read_disk(late_profile) == corrupt);
    CHECK(entries_on_disk(late_directory) == 1u);
}

void test_pages_reload_and_sync() {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("mod", "ui", R"luau(
        ui.submenu { id = "tactics", label = "Tactics" }
        ui.choice { id = "stance", label = "Stance", parent = "tactics",
                    choices = { "Normal", "Focus" }, default = 1 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"mod"};
    ModOptions options = build_or_fail(host, packs);

    ModOverlay overlay;
    overlay.open();
    RenderFrameOutput frame;
    overlay.draw(frame, options, 1280u, 720u);
    CHECK(find_label(frame, "Tactics") != nullptr);
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    overlay.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.draw(frame, options, 1280u, 720u);
    CHECK(find_label(frame, "Stance") != nullptr);
    CHECK(find_label(frame, "Normal") != nullptr);

    overlay.invalidate();
    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .eval_mod_chunk("mod", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement", default = false }
    )luau")
                .has_value());
    ModOptions replaced = build_or_fail(reload_host, packs);
    overlay.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.draw(frame, replaced, 1280u, 720u);
    CHECK(find_label(frame, "Replacement") != nullptr);
    CHECK(find_label(frame, "Stance") == nullptr);

    overlay.sync(&replaced);
    CHECK(overlay.is_open());
    overlay.sync(nullptr);
    CHECK_FALSE(overlay.is_open());
}

TEST_CASE("mod_overlay: profile state, modal input, saving, and drawer lifecycle") {
    fixtures::TemporaryDirectory temporary;
    test_load_and_commit(temporary.path());
    test_corrupt_profile_untouched(temporary.path());
    test_pages_reload_and_sync();
}

TEST_CASE("mod_overlay: invalidate resets drafts/navigation and close then reload starts fresh") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "boost", label = "Boost", default = true }
        ui.slider { id = "power", label = "Power", min = 1, max = 10, default = 4 }
        ui.submenu { id = "tactics", label = "Tactics" }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions options = build_or_fail(host, packs);

    ModOverlay overlay;
    overlay.open();
    RenderFrameOutput frame;
    CHECK(handle_pressed(overlay, HostInputDown, options));
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(handle_pressed(overlay, HostInputLeft, options));
    overlay.draw(frame, options, 1280u, 720u);
    CHECK(find_label(frame, "< 3 >") != nullptr);
    CHECK(options.rows()[1].value == 4);

    // F7/rebind reset discards drafts and page navigation while leaving the menu open.
    overlay.reclaim(frame);
    overlay.invalidate();
    CHECK(overlay.is_open());
    frame.quads.clear();
    frame.labels.clear();
    overlay.draw(frame, options, 1280u, 720u);
    CHECK(find_label(frame, "< 3 >") == nullptr);
    CHECK(find_label(frame, "4") != nullptr);
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(handle_pressed(overlay, HostInputLeft, options));
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(options.rows()[0].value == 0);
    CHECK(options.rows()[1].value == 4);

    // F6 closes cleanly, dropping the page and draft before a replacement options load.
    CHECK(handle_pressed(overlay, HostInputDown, options));
    CHECK(handle_pressed(overlay, HostInputConfirm, options));
    CHECK(handle_pressed(overlay, HostInputLeft, options));
    overlay.reclaim(frame);
    overlay.close();
    CHECK_FALSE(overlay.is_open());
    InputSnapshot ignored = pressed(HostInputConfirm);
    CHECK_FALSE(overlay.handle_input(ignored, options));
    CHECK(ignored.pressed_mask == HostInputConfirm);
    CHECK(ignored.held_mask == HostInputConfirm);
    CHECK(options.rows()[1].value == 4);

    SimWorld reload_world;
    LuauHost reload_host{reload_world};
    REQUIRE(reload_host
                .eval_mod_chunk("m", "ui", R"luau(
        ui.toggle { id = "other", label = "Replacement", default = false }
    )luau")
                .has_value());
    ModOptions replaced = build_or_fail(reload_host, packs);
    frame.quads.clear();
    frame.labels.clear();
    overlay.open();
    overlay.draw(frame, replaced, 1280u, 720u);
    CHECK(find_label(frame, "Replacement") != nullptr);
    CHECK(find_label(frame, "Boost") == nullptr);
    CHECK(find_label(frame, "< 3 >") == nullptr);
    CHECK(handle_pressed(overlay, HostInputConfirm, replaced));
    CHECK(handle_pressed(overlay, HostInputRight, replaced));
    CHECK(handle_pressed(overlay, HostInputConfirm, replaced));
    CHECK(replaced.rows()[0].value == 1);
}

TEST_CASE("mod_overlay: sync drops drafts when the borrowed options instance changes") {
    SimWorld world;
    LuauHost host{world};
    REQUIRE(host.eval_mod_chunk("m", "ui", R"luau(
        ui.slider { id = "power", label = "Power", min = 1, max = 10, default = 4 }
    )luau")
                .has_value());
    const std::vector<Str> packs{"m"};
    ModOptions first = build_or_fail(host, packs);
    ModOptions second = build_or_fail(host, packs);

    ModOverlay overlay;
    overlay.open();
    overlay.sync(&first);
    CHECK(handle_pressed(overlay, HostInputConfirm, first));
    CHECK(handle_pressed(overlay, HostInputLeft, first));
    RenderFrameOutput frame;
    overlay.draw(frame, first, 1280u, 720u);
    CHECK(find_label(frame, "< 3 >") != nullptr);

    overlay.sync(&first);
    overlay.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.draw(frame, first, 1280u, 720u);
    CHECK(find_label(frame, "< 3 >") != nullptr);

    overlay.reclaim(frame);
    frame.quads.clear();
    frame.labels.clear();
    overlay.sync(&second);
    CHECK(overlay.is_open());
    overlay.draw(frame, second, 1280u, 720u);
    CHECK(find_label(frame, "< 3 >") == nullptr);
    CHECK(find_label(frame, "4") != nullptr);
    CHECK(handle_pressed(overlay, HostInputConfirm, second));
    CHECK(second.rows()[0].value == 4);
}

TEST_CASE("mod_overlay: modal edges stay out of gameplay and reload still reaches the game") {
    SimWorld world;
    LuauHost host{world};
    const std::vector<Str> packs{"m"};
    auto empty = build_or_fail(host, packs);
    ModOverlay overlay;
    InputSnapshot input{};
    input.pressed_mask = InputKeyMods | InputKeyConfirm;
    CHECK_FALSE(overlay.consume(input, &empty));
    CHECK_FALSE(overlay.is_open());
    CHECK(input.pressed_mask == HostInputConfirm);
    REQUIRE(host.eval_mod_chunk("m", "ui", R"(ui.toggle {id="enabled",label="Enabled",default=true})"));
    auto options = build_or_fail(host, packs);
    input.pressed_mask |= InputKeyMods;
    REQUIRE(overlay.consume(input, &options));
    CHECK(overlay.is_open());
    CHECK(input.pressed_mask == 0);
    input.pressed_mask = HostInputCancel;
    REQUIRE(overlay.consume(input, &options));
    CHECK_FALSE(overlay.is_open());
    CHECK(input.pressed_mask == 0);
    input.pressed_mask = InputKeyMods;
    REQUIRE(overlay.consume(input, &options));
    input.held_mask = HostInputRight;
    input.pressed_mask = InputKeyReload | InputKeyConfirm;
    CHECK_FALSE(overlay.consume(input, &options));
    CHECK_FALSE(overlay.is_open());
    CHECK(input.held_mask == 0);
    CHECK(input.pressed_mask == InputKeyReload);
}

TEST_CASE("mod_overlay: F10 opens the mods overlay while save and reload bindings stay exact") {
    InputActionMap map;
    CHECK(InputKeyMods == (1u << 29u));
    CHECK((InputKeyMods & (InputKeySave | InputKeyReload | InputKeyReloadGame | InputKeyShare | InputKeyLoad |
                           InputKeyScreenshot)) == 0u);
    CHECK(map.action_name(InputKeyMods) == "mods");
    CHECK(map.action_mask_for_key(62u) == InputKeySave);
    CHECK(map.action_mask_for_key(63u) == InputKeyReload);
    CHECK(map.action_mask_for_key(64u) == InputKeyReloadGame);
    CHECK(map.action_mask_for_key(67u) == InputKeyMods);
    for (const auto& [sc, bit] : map.key_bindings()) {
        if (sc == 67u) CHECK(bit == InputKeyMods);
    }

    const Str toml = map.serialize_toml();
    InputActionMap restored;
    REQUIRE(restored.load_toml(toml));
    CHECK(restored.action_mask_for_key(62u) == InputKeySave);
    CHECK(restored.action_mask_for_key(63u) == InputKeyReload);
    CHECK(restored.action_mask_for_key(64u) == InputKeyReloadGame);
    CHECK(restored.action_mask_for_key(67u) == InputKeyMods);
}

} // namespace
