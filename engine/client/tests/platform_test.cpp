#include <engine/client/interpolation.hpp>
#include <engine/client/platform.hpp>
#include <foundation/paths/utf8.hpp>

#include <chrono>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace {

using namespace engine::client;

TEST_CASE("platform: fixed simulation deadlines preserve phase and bound stalls") {
    const FrameSchedule::Clock::time_point start;
    const auto dt = FrameSchedule::interval;
    FrameSchedule frames(start);
    CHECK(frames.advance(start) == 1);
    CHECK(frames.advance(start + dt / 2) == 0);
    CHECK(frames.advance(start + 3 * dt + dt / 2) == 3);
    CHECK(frames.deadline() == start + 4 * dt);
    CHECK(frames.advance(start + 500 * dt) == FrameSchedule::catch_up_limit);
    CHECK(frames.deadline() == start + 501 * dt);
    CHECK(frames.advance(start + 501 * dt) == 1);
    FrameSchedule pal(start, std::chrono::milliseconds{20});
    CHECK(pal.advance(start + std::chrono::milliseconds{79}) == 4);
    CHECK(pal.deadline() == start + std::chrono::milliseconds{80});
    CHECK(pal.sleep_duration(start + std::chrono::milliseconds{75}) == std::chrono::milliseconds{5});
    CHECK(pal.sleep_duration(start + std::chrono::milliseconds{80}) == std::chrono::nanoseconds{0});
    CHECK(pal.sleep_duration(start + std::chrono::milliseconds{95}) == std::chrono::nanoseconds{0});
}

TEST_CASE("platform: query_system_ram_mb reports positive RAM when SDL3 is enabled") {
#if defined(ENGINE_HAS_SDL3)
    CHECK(query_system_ram_mb() > 0u);
#else
    CHECK(query_system_ram_mb() == 0u);
#endif
}

TEST_CASE("platform: package module defaults follow the executable and preserve absolute names") {
    namespace fs = std::filesystem;
    const auto program = fs::temp_directory_path() / "package" / "bin" / "player";
    const auto absolute = (program.parent_path() / "custom").string();
    CHECK(resolve_default_module_path("", program.string()).empty());
    CHECK(resolve_default_module_path(absolute, program.string()) == absolute);

    auto base = program.parent_path();
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir && *dir) base = dir;
#endif
    const fs::path resolved{resolve_default_module_path("sub/game", program.string())};
    CHECK(resolved == (base / ".." / "lib" / "sub" / "game").lexically_normal());
}

TEST_CASE("platform: sdl_window_platform_lifecycle_and_synthetic_events") {
#if defined(ENGINE_HAS_SDL3)
    SdlWindowPlatform platform;
    WindowDesc desc{};
    desc.title = "Engine Platform Test";
    desc.width = 640u;
    desc.height = 360u;
    desc.headless = false;

    REQUIRE(platform.initialize(desc));
    REQUIRE(platform.native_window() != nullptr);
    CHECK(!platform.should_close());
    CHECK(platform.framebuffer_size().x == 640u);
    CHECK(platform.framebuffer_size().y == 360u);

    platform.poll_events();
    CHECK(!platform.should_close());

    // Push synthetic key down (Confirm = Return)
    SDL_Event key_ev{};
    key_ev.type = SDL_EVENT_KEY_DOWN;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = true;
    REQUIRE(SDL_PushEvent(&key_ev));

    platform.poll_events();
    CHECK(platform.is_key_down(static_cast<u32>(SDL_SCANCODE_RETURN)));
    CHECK((platform.input_mask() & InputKeyConfirm) != 0u);

    CHECK((platform.pressed_mask() & InputKeyConfirm) != 0u);
    platform.poll_events();
    CHECK((platform.pressed_mask() & InputKeyConfirm) == 0u);

    // Releasing one of two aliases does not cancel the other.
    key_ev.key.scancode = SDL_SCANCODE_Z;
    REQUIRE(SDL_PushEvent(&key_ev));
    key_ev.type = SDL_EVENT_KEY_UP;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = false;
    REQUIRE(SDL_PushEvent(&key_ev));
    platform.poll_events();
    CHECK((platform.input_mask() & InputKeyConfirm) != 0u);

    // A quick tap can be released before the next simulation tick.
    key_ev.key.scancode = SDL_SCANCODE_H;
    key_ev.key.down = true;
    key_ev.type = SDL_EVENT_KEY_DOWN;
    REQUIRE(SDL_PushEvent(&key_ev));
    key_ev.type = SDL_EVENT_KEY_UP;
    key_ev.key.down = false;
    REQUIRE(SDL_PushEvent(&key_ev));
    platform.wait_event_timeout_ms(1);
    CHECK((platform.pressed_mask() & InputKeyAuxWest) != 0u);
    CHECK((platform.pressed_mask() & InputKeyEscape) == 0u);
    CHECK((platform.input_mask() & InputKeyAuxWest) == 0u);

    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = -1;
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    SDL_Event click{};
    click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    click.button.button = SDL_BUTTON_RIGHT;
    click.button.down = true;
    REQUIRE(SDL_PushEvent(&click));
    REQUIRE(SDL_PushEvent(&wheel));
    platform.poll_events();
    CHECK((platform.pressed_mask() & InputKeyUp) != 0u);
    CHECK((platform.input_mask() & InputKeyCancel) != 0u);
    CHECK((platform.input_mask() & InputKeyUp) == 0u);
    REQUIRE(SDL_PushEvent(&wheel));
    platform.poll_events();
    CHECK((platform.pressed_mask() & InputKeyUp) != 0u);

    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    REQUIRE(SDL_PushEvent(&lost));
    platform.poll_events();
    CHECK((platform.input_mask() & (InputKeyConfirm | InputKeyCancel)) == 0u);

    // Push synthetic quit event
    SDL_Event quit_ev{};
    quit_ev.type = SDL_EVENT_QUIT;
    REQUIRE(SDL_PushEvent(&quit_ev));

    platform.poll_events();
    CHECK(platform.should_close());

    platform.shutdown();
    CHECK(platform.native_window() == nullptr);
#else
    CHECK(true);
#endif
}

#if defined(ENGINE_HAS_SDL3)
TEST_CASE("platform: shutting down one window keeps another window usable") {
    SdlWindowPlatform first;
    SdlWindowPlatform second;
    REQUIRE(first.initialize({}));
    REQUIRE(second.initialize({}));
    first.shutdown();
    REQUIRE(SDL_WasInit(SDL_INIT_VIDEO) == SDL_INIT_VIDEO);
    CHECK(SDL_GetWindowID(static_cast<SDL_Window*>(second.native_window())) != 0u);
}

TEST_CASE("platform: gamepad hotplug, stick dead zone, button hold and disconnect") {
    SdlWindowPlatform platform;
    REQUIRE(platform.initialize({}));
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    const auto id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(id != 0);
    platform.poll_events();
    auto* pad = SDL_GetGamepadFromID(id);
    REQUIRE(pad != nullptr);
    auto* stick = SDL_GetGamepadJoystick(pad);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 30000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTY, -500));
    platform.poll_events();
    constexpr u32 active = InputKeyConfirm | InputKeyRight;
    CHECK((platform.pressed_mask() & active) == active);
    CHECK((platform.input_mask() & InputKeyUp) == 0u);
    platform.poll_events();
    CHECK((platform.pressed_mask() & active) == 0u);
    CHECK((platform.input_mask() & active) == active);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_LEFT_STICK, true));
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_BACK, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 8000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTY, -8000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHTX, -20000));
    platform.poll_events();
    constexpr u32 clicks = InputKeyLeftStick | InputKeyRightStick | InputKeySelect;
    constexpr u32 diagonal = InputKeyRight | InputKeyUp | InputKeyPrevious;
    CHECK((platform.input_mask() & clicks) == clicks);
    CHECK((platform.input_mask() & diagonal) == diagonal);
    CHECK((platform.input_mask() & (InputKeyAction | InputKeyLeader)) == 0u);

    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767));
    platform.poll_events();
    constexpr u32 triggers = InputKeyLeftTrigger | InputKeyRightTrigger;
    CHECK((platform.input_mask() & triggers) == triggers);
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    REQUIRE(SDL_PushEvent(&lost));
    platform.poll_events();
    CHECK(platform.input_mask() == 0u);
    CHECK(platform.pressed_mask() == 0u);
    lost.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    REQUIRE(SDL_PushEvent(&lost));
    platform.poll_events();
    CHECK((platform.input_mask() & triggers) == triggers);

    REQUIRE(SDL_DetachVirtualJoystick(id));
    platform.poll_events();
    CHECK((platform.input_mask() & active) == 0u);
}
#endif

TEST_CASE("platform: input action map rebind, collision eviction, and TOML round-trip") {
    InputActionMap map;
    CHECK((map.action_mask_for_key(40u) & InputKeyConfirm) != 0u); // Return
    CHECK((map.action_mask_for_key(9u) & InputKeyAction) != 0u);   // F

    map.rebind_primary_key(InputKeyConfirm, 13u); // J
    CHECK((map.action_mask_for_key(13u) & InputKeyConfirm) != 0u);
    CHECK((map.action_mask_for_key(40u) & InputKeyConfirm) == 0u);

    // Rebinding Action onto J evicts Confirm from J cleanly.
    map.rebind_primary_key(InputKeyAction, 13u);
    CHECK((map.action_mask_for_key(13u) & InputKeyAction) != 0u);
    CHECK((map.action_mask_for_key(13u) & InputKeyConfirm) == 0u);

    map.rebind_primary_key(InputKeyCancel, 49u); // Backslash needs escaping in TOML.
    const Str toml = map.serialize_toml();
    InputActionMap restored;
    REQUIRE(restored.load_toml(toml));
    CHECK(restored.action_mask_for_key(49u) == InputKeyCancel);
    CHECK(restored.action_mask_for_key(13u) == map.action_mask_for_key(13u));

    CHECK_FALSE(restored.load_toml("[keyboard]\nconfirm = []\nconfirm = [\"Z\"]"));
    CHECK(restored.action_mask_for_key(13u) == InputKeyAction);
    restored.reset_defaults();
    CHECK((restored.action_mask_for_key(40u) & InputKeyConfirm) != 0u);
}

TEST_CASE("platform: host-only playback controls are optional rebindable bindings") {
    InputActionMap map;
    CHECK(InputKeyPause == (1u << 25u));
    CHECK(InputKeyFrameStep == (1u << 26u));
    CHECK(InputKeyFastForward == (1u << 27u));
    CHECK(InputKeyScreenshot == (1u << 28u));
    CHECK(map.action_name(InputKeyPause) == "pause");
    CHECK(map.action_name(InputKeyFrameStep) == "frame_step");
    CHECK(map.action_name(InputKeyFastForward) == "fast_forward");
    CHECK(map.action_name(InputKeyScreenshot) == "screenshot");
    CHECK((map.action_mask_for_key(19u) & InputKeyPause) != 0u);
    CHECK((map.action_mask_for_key(55u) & InputKeyFrameStep) != 0u);
    CHECK((map.action_mask_for_key(225u) & InputKeyFastForward) != 0u);
    CHECK((map.action_mask_for_key(69u) & InputKeyScreenshot) != 0u);

    // Partial TOML preserves defaults for omitted host controls.
    REQUIRE(map.load_toml("[keyboard]\nconfirm = [\"Key#40\"]\n"));
    CHECK((map.action_mask_for_key(19u) & InputKeyPause) != 0u);

    REQUIRE(map.load_toml("[keyboard]\npause = [\"Key#70\"]\nframe_step = []\n"
                          "fast_forward = [\"Key#71\"]\nscreenshot = [\"Key#72\"]\n"));
    CHECK(map.action_mask_for_key(70u) == InputKeyPause);
    CHECK(map.action_mask_for_key(71u) == InputKeyFastForward);
    CHECK(map.action_mask_for_key(72u) == InputKeyScreenshot);
    CHECK(map.action_mask_for_key(19u) == InputKeyNone);
    CHECK(map.action_mask_for_key(55u) == InputKeyNone);

    map.rebind_primary_key(InputKeyPause, 73u);
    CHECK(map.action_mask_for_key(73u) == InputKeyPause);
    CHECK(map.action_mask_for_key(70u) == InputKeyNone);
}

TEST_CASE("platform: mods host key is free of quick save, reload, and module reload bindings") {
    InputActionMap map;
    CHECK(InputKeyMods == (1u << 29u));
    CHECK(map.action_name(InputKeyMods) == "mods");
    CHECK(map.action_mask_for_key(62u) == InputKeySave);       // F5 quick save
    CHECK(map.action_mask_for_key(63u) == InputKeyReload);     // F6 reload mods
    CHECK(map.action_mask_for_key(64u) == InputKeyReloadGame); // F7 reload module
    CHECK(map.action_mask_for_key(67u) == InputKeyMods);       // F10 mods overlay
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

    InputActionMap partial;
    REQUIRE(partial.load_toml("[keyboard]\nconfirm = [\"Key#13\"]\n"));
    CHECK(partial.action_mask_for_key(62u) == InputKeySave);
    CHECK(partial.action_mask_for_key(67u) == InputKeyMods);

    for (const auto& [bit, name] : map.summary_labels()) {
        (void)name;
        CHECK(bit != InputKeyMods);
    }
}

TEST_CASE("platform: polling file watcher classifies and recursively detects mod scripts, textures, and locales") {
    using namespace engine::core;

    CHECK(classify_watched_path("scripts/control.luau") == WatchAssetKind::Script);
    CHECK(classify_watched_path("textures/hero.png") == WatchAssetKind::Texture);
    CHECK(classify_watched_path("locales/en.toml") == WatchAssetKind::Locale);
    CHECK(classify_watched_path("data/items.toml") == WatchAssetKind::Data);

    namespace fs = std::filesystem;
    const fs::path root =
        fs::temp_directory_path() /
        ("openbof_watch_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "scripts");
    fs::create_directories(root / "locales");
    {
        std::ofstream(root / "scripts/control.luau") << "return 1\n";
        std::ofstream(root / "locales/en.toml") << "hello = \"world\"\n";
    }

    auto watcher = make_polling_file_watcher(0u);
    REQUIRE(watcher->watch_directory(root.string()));
    CHECK(watcher->poll_changes().empty());

    // Modify script and create texture.
    {
        std::ofstream(root / "scripts/control.luau") << "return 2 -- edited\n";
        std::ofstream(root / "hero.png", std::ios::binary) << "PNGDATA";
    }
    const auto changes = watcher->poll_changes();
    REQUIRE(changes.size() == 2u);
    bool saw_script = false;
    bool saw_tex = false;
    for (const auto& ev : changes) {
        if (ev.path == "scripts/control.luau" && ev.kind == WatchAssetKind::Script && !ev.removed) saw_script = true;
        if (ev.path == "hero.png" && ev.kind == WatchAssetKind::Texture && !ev.removed) saw_tex = true;
    }
    CHECK(saw_script);
    CHECK(saw_tex);

    // Remove locale file.
    fs::remove(root / "locales/en.toml");
    const auto removed = watcher->poll_changes();
    REQUIRE(removed.size() == 1u);
    CHECK(removed[0].path == "locales/en.toml");
    CHECK(removed[0].kind == WatchAssetKind::Locale);
    CHECK(removed[0].removed);

    // Debounced watcher suppresses changes until the interval elapses.
    auto debounced = make_polling_file_watcher(60'000u);
    REQUIRE(debounced->watch_directory(root.string()));
    {
        std::ofstream(root / "debounced.luau") << "return 3\n";
    }
    CHECK(debounced->poll_changes().empty());

    debounced->stop();
    watcher->stop();
    fs::remove_all(root);
}

TEST_CASE("platform: poll file watcher tracks multiple roots with full paths and stops") {
    namespace fs = std::filesystem;
    const fs::path base =
        fs::temp_directory_path() /
        ("openbof_watch_roots_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path root_a = base / "a";
    const fs::path root_b = base / "b";
    fs::create_directories(root_a / "scripts");
    fs::create_directories(root_b / "scripts");
    {
        std::ofstream(root_a / "scripts/shared.luau") << "return 1\n";
        std::ofstream(root_b / "scripts/shared.luau") << "return 1\n";
    }

    PollFileWatcher watcher;
    REQUIRE(watcher.watch_directory(root_a.string()));
    REQUIRE(watcher.watch_directory(root_b.string()));
    CHECK(watcher.poll_changes().empty());

    // The same relative filename in another root must not mask changes in this root.
    {
        std::ofstream(root_b / "scripts/shared.luau") << "return 22\n";
    }
    const auto single = watcher.poll_changes();
    REQUIRE(single.size() == 1u);
    const Str path_a = (root_a / "scripts/shared.luau").string();
    const Str path_b = (root_b / "scripts/shared.luau").string();
    CHECK(single[0].path == path_b);
    CHECK(single[0].kind == engine::core::WatchAssetKind::Script);

    {
        std::ofstream(root_a / "scripts/shared.luau") << "return 333\n";
        std::ofstream(root_b / "scripts/shared.luau") << "return 4444\n";
    }
    const auto both = watcher.poll_changes();
    REQUIRE(both.size() == 2u);
    CHECK(both[0].path == (path_a < path_b ? path_a : path_b));
    CHECK(both[1].path == (path_a < path_b ? path_b : path_a));

    fs::remove(root_b / "scripts/shared.luau");
    const auto removed = watcher.poll_changes();
    REQUIRE(removed.size() == 1u);
    CHECK(removed[0].path == path_b);
    CHECK(removed[0].removed);

    watcher.stop();
    {
        std::ofstream(root_a / "scripts/shared.luau") << "return 55555\n";
    }
    CHECK(watcher.poll_changes().empty());

    // Factory watchers stay relative and isolate identically named files per root.
    {
        std::ofstream(root_b / "scripts/shared.luau") << "return 55555\n";
    }
    auto relative = make_polling_file_watcher(0u);
    REQUIRE(relative->watch_directory(root_a.string()));
    REQUIRE(relative->watch_directory(root_b.string()));
    CHECK(relative->poll_changes().empty());
    {
        std::ofstream(root_b / "scripts/shared.luau") << "return 666666\n";
    }
    const auto relative_changes = relative->poll_changes();
    REQUIRE(relative_changes.size() == 1u);
    CHECK(relative_changes[0].path == "scripts/shared.luau");

    relative->stop();
    fs::remove_all(base);
}

TEST_CASE("platform: package module defaults preserve UTF-8 paths and reject NUL") {
    namespace fs = std::filesystem;
    using foundation::paths::path_from_utf8;
    using foundation::paths::path_to_utf8;
    constexpr StrView kName = "\xE6\xB8\xAC\xE8\xA9\xA6"; // 測試

    const fs::path program = fs::temp_directory_path() / "package" / "bin" / "player";
    const Str relative = Str{"sub/game_"} + Str{kName};
    const Str resolved = resolve_default_module_path(relative, path_to_utf8(program));
    REQUIRE_FALSE(resolved.empty());
    CHECK(StrView{resolved}.find(kName) != StrView::npos);

    fs::path base = program.parent_path();
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir && *dir) base = path_from_utf8(dir);
#endif
    CHECK(path_from_utf8(resolved) == (base / ".." / "lib" / path_from_utf8(relative)).lexically_normal());

    const Str absolute = path_to_utf8(fs::temp_directory_path() / path_from_utf8(relative));
    CHECK(resolve_default_module_path(absolute, path_to_utf8(program)) == absolute);

    Str embedded_nul = relative;
    embedded_nul.push_back('\0');
    CHECK(
        resolve_default_module_path(StrView{embedded_nul.data(), embedded_nul.size()}, path_to_utf8(program)).empty());
}

TEST_CASE("platform: polling watcher preserves UTF-8 paths and rejects NUL roots") {
    namespace fs = std::filesystem;
    using foundation::paths::path_from_utf8;
    using foundation::paths::path_to_utf8;
    constexpr StrView kName = "\xE6\xB8\xAC\xE8\xA9\xA6"; // 測試

    const Str tag = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path root = fs::temp_directory_path() / path_from_utf8("openbof_watch_utf8_" + tag + "_" + Str{kName});
    const fs::path script = root / path_from_utf8("scripts/control_" + Str{kName} + ".luau");
    const fs::path note = root / path_from_utf8("note_" + Str{kName} + ".toml");
    fs::create_directories(script.parent_path());
    {
        std::ofstream(script) << "return 1\n";
    }

    auto watcher = make_polling_file_watcher(0u);
    constexpr char kBadRoot[] = "bad\0root";
    CHECK_FALSE(watcher->watch_directory(StrView{kBadRoot, sizeof(kBadRoot) - 1}));
    REQUIRE(watcher->watch_directory(path_to_utf8(root)));
    CHECK(watcher->poll_changes().empty());

    {
        std::ofstream(script) << "return 22\n";
        std::ofstream(note) << "value = 1\n";
    }
    const auto changes = watcher->poll_changes();
    REQUIRE(changes.size() == 2u);
    const Str script_relative = "scripts/control_" + Str{kName} + ".luau";
    const Str note_relative = "note_" + Str{kName} + ".toml";
    bool saw_script = false;
    bool saw_note = false;
    for (const auto& ev : changes) {
        if (ev.path == script_relative) {
            CHECK(ev.kind == engine::core::WatchAssetKind::Script);
            CHECK_FALSE(ev.removed);
            saw_script = true;
        }
        if (ev.path == note_relative) {
            CHECK(ev.kind == engine::core::WatchAssetKind::Data);
            CHECK_FALSE(ev.removed);
            saw_note = true;
        }
    }
    CHECK(saw_script);
    CHECK(saw_note);
    watcher->stop();

    PollFileWatcher full;
    REQUIRE(full.watch_directory(path_to_utf8(root)));
    {
        std::ofstream(script) << "return 333\n";
    }
    const auto touched = full.poll_changes();
    REQUIRE(touched.size() == 1u);
    CHECK(touched[0].path == path_to_utf8(root / path_from_utf8(script_relative)));
    CHECK(StrView{touched[0].path}.find(kName) != StrView::npos);
    CHECK_FALSE(touched[0].removed);
    full.stop();
    fs::remove_all(root);
}

} // namespace
