#include <engine/base/paths/utf8.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/platform.hpp>

#include <chrono>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace {

using namespace client;

TEST_CASE("platform: fixed simulation deadlines preserve phase and bound stalls") {
    const FrameSchedule::Clock::time_point start;
    const auto dt = FrameSchedule::kInterval;
    FrameSchedule frames(start);
    CHECK(frames.Advance(start) == 1);
    CHECK(frames.Advance(start + dt / 2) == 0);
    CHECK(frames.Advance(start + 3 * dt + dt / 2) == 3);
    CHECK(frames.Deadline() == start + 4 * dt);
    CHECK(frames.Advance(start + 500 * dt) == FrameSchedule::kCatchUpLimit);
    CHECK(frames.Deadline() == start + 501 * dt);
    CHECK(frames.Advance(start + 501 * dt) == 1);
    FrameSchedule pal(start, std::chrono::milliseconds{20});
    CHECK(pal.Advance(start + std::chrono::milliseconds{79}) == 4);
    CHECK(pal.Deadline() == start + std::chrono::milliseconds{80});
    CHECK(pal.SleepDuration(start + std::chrono::milliseconds{75}) == std::chrono::milliseconds{5});
    CHECK(pal.SleepDuration(start + std::chrono::milliseconds{80}) == std::chrono::nanoseconds{0});
    CHECK(pal.SleepDuration(start + std::chrono::milliseconds{95}) == std::chrono::nanoseconds{0});
}

TEST_CASE("platform: query_system_ram_mb reports positive RAM when SDL3 is enabled") {
#if defined(ENGINE_HAS_SDL3)
    CHECK(QuerySystemRamMb() > 0u);
#else
    CHECK(query_system_ram_mb() == 0u);
#endif
}

TEST_CASE("platform: package module defaults follow the executable and preserve absolute names") {
    namespace fs = std::filesystem;
    const auto program = fs::temp_directory_path() / "package" / "bin" / "player";
    const auto absolute = (program.parent_path() / "custom").string();
    CHECK(ResolveDefaultModulePath("", program.string()).empty());
    CHECK(ResolveDefaultModulePath(absolute, program.string()) == absolute);

    auto base = program.parent_path();
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir && *dir) base = dir;
#endif
    const fs::path resolved{ResolveDefaultModulePath("sub/game", program.string())};
    CHECK(resolved == (base / ".." / "lib" / "sub" / "game").lexically_normal());
}

TEST_CASE("platform: sdl_window_platform_lifecycle_and_synthetic_events") {
#if defined(ENGINE_HAS_SDL3)
    SDLWindowPlatform platform;
    WindowDesc desc{};
    desc.title = "Engine Platform Test";
    desc.width = 640u;
    desc.height = 360u;
    desc.headless = false;

    REQUIRE(platform.Initialize(desc));
    REQUIRE(platform.NativeWindow() != nullptr);
    CHECK(!platform.ShouldClose());
    CHECK(platform.FramebufferSize().x == 640u);
    CHECK(platform.FramebufferSize().y == 360u);

    platform.PollEvents();
    CHECK(!platform.ShouldClose());

    // Push synthetic key down (Confirm = Return)
    SDL_Event key_ev{};
    key_ev.type = SDL_EVENT_KEY_DOWN;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = true;
    REQUIRE(SDL_PushEvent(&key_ev));

    platform.PollEvents();
    CHECK(platform.IsKeyDown(static_cast<u32>(SDL_SCANCODE_RETURN)));
    CHECK((platform.InputMask() & InputKeyConfirm) != 0u);

    CHECK((platform.PressedMask() & InputKeyConfirm) != 0u);
    platform.PollEvents();
    CHECK((platform.PressedMask() & InputKeyConfirm) == 0u);

    // Releasing one of two aliases does not cancel the other.
    key_ev.key.scancode = SDL_SCANCODE_Z;
    REQUIRE(SDL_PushEvent(&key_ev));
    key_ev.type = SDL_EVENT_KEY_UP;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = false;
    REQUIRE(SDL_PushEvent(&key_ev));
    platform.PollEvents();
    CHECK((platform.InputMask() & InputKeyConfirm) != 0u);

    // A quick tap can be released before the next simulation tick.
    key_ev.key.scancode = SDL_SCANCODE_H;
    key_ev.key.down = true;
    key_ev.type = SDL_EVENT_KEY_DOWN;
    REQUIRE(SDL_PushEvent(&key_ev));
    key_ev.type = SDL_EVENT_KEY_UP;
    key_ev.key.down = false;
    REQUIRE(SDL_PushEvent(&key_ev));
    platform.WaitEventTimeoutMs(1);
    CHECK((platform.PressedMask() & InputKeyAuxWest) != 0u);
    CHECK((platform.PressedMask() & InputKeyEscape) == 0u);
    CHECK((platform.InputMask() & InputKeyAuxWest) == 0u);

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
    platform.PollEvents();
    CHECK((platform.PressedMask() & InputKeyUp) != 0u);
    CHECK((platform.InputMask() & InputKeyCancel) != 0u);
    CHECK((platform.InputMask() & InputKeyUp) == 0u);
    REQUIRE(SDL_PushEvent(&wheel));
    platform.PollEvents();
    CHECK((platform.PressedMask() & InputKeyUp) != 0u);
    CHECK(platform.CurrentMouseState().wheel_y == 1);

    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.x = 160.0f;
    motion.motion.y = 180.0f;
    SDL_Event mid_down{};
    mid_down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    mid_down.button.button = SDL_BUTTON_MIDDLE;
    mid_down.button.down = true;
    mid_down.button.x = 160.0f;
    mid_down.button.y = 180.0f;
    SDL_Event f12{};
    f12.type = SDL_EVENT_KEY_DOWN;
    f12.key.scancode = SDL_SCANCODE_F12;
    f12.key.down = true;
    REQUIRE(SDL_PushEvent(&motion));
    REQUIRE(SDL_PushEvent(&mid_down));
    REQUIRE(SDL_PushEvent(&f12));
    platform.PollEvents();
    const MouseState ms = platform.CurrentMouseState();
    CHECK(ms.normalized_pos.x == doctest::Approx(0.25f));
    CHECK(ms.normalized_pos.y == doctest::Approx(0.5f));
    CHECK((ms.held_buttons & kMouseButtonMiddle) != 0u);
    CHECK((ms.pressed_buttons & kMouseButtonMiddle) != 0u);
    CHECK(platform.ConsumeEditorTogglePressed());
    CHECK_FALSE(platform.ConsumeEditorTogglePressed());
    platform.PollEvents();
    CHECK(platform.CurrentMouseState().pressed_buttons == 0u);
    CHECK(platform.CurrentMouseState().wheel_y == 0);

    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    REQUIRE(SDL_PushEvent(&lost));
    platform.PollEvents();
    CHECK((platform.InputMask() & (InputKeyConfirm | InputKeyCancel)) == 0u);

    // Push synthetic quit event
    SDL_Event quit_ev{};
    quit_ev.type = SDL_EVENT_QUIT;
    REQUIRE(SDL_PushEvent(&quit_ev));

    platform.PollEvents();
    CHECK(platform.ShouldClose());

    platform.Shutdown();
    CHECK(platform.NativeWindow() == nullptr);
#else
    CHECK(true);
#endif
}

#if defined(ENGINE_HAS_SDL3)
TEST_CASE("platform: shutting down one window keeps another window usable") {
    SDLWindowPlatform first;
    SDLWindowPlatform second;
    REQUIRE(first.Initialize({}));
    REQUIRE(second.Initialize({}));
    first.Shutdown();
    REQUIRE(SDL_WasInit(SDL_INIT_VIDEO) == SDL_INIT_VIDEO);
    CHECK(SDL_GetWindowID(static_cast<SDL_Window*>(second.NativeWindow())) != 0u);
}

TEST_CASE("platform: gamepad hotplug, stick dead zone, button hold and disconnect") {
    SDLWindowPlatform platform;
    REQUIRE(platform.Initialize({}));
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    const auto id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(id != 0);
    platform.PollEvents();
    auto* pad = SDL_GetGamepadFromID(id);
    REQUIRE(pad != nullptr);
    auto* stick = SDL_GetGamepadJoystick(pad);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 30000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTY, -500));
    platform.PollEvents();
    constexpr u32 kActive = InputKeyConfirm | InputKeyRight;
    CHECK((platform.PressedMask() & kActive) == kActive);
    CHECK((platform.InputMask() & InputKeyUp) == 0u);
    platform.PollEvents();
    CHECK((platform.PressedMask() & kActive) == 0u);
    CHECK((platform.InputMask() & kActive) == kActive);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_LEFT_STICK, true));
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true));
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_BACK, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 8000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTY, -8000));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHTX, -20000));
    platform.PollEvents();
    constexpr u32 kClicks = InputKeyLeftStick | InputKeyRightStick | InputKeySelect;
    constexpr u32 kDiagonal = InputKeyRight | InputKeyUp | InputKeyPrevious;
    CHECK((platform.InputMask() & kClicks) == kClicks);
    CHECK((platform.InputMask() & kDiagonal) == kDiagonal);
    CHECK((platform.InputMask() & (InputKeyAction | InputKeyLeader)) == 0u);

    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767));
    platform.PollEvents();
    constexpr u32 kTriggers = InputKeyLeftTrigger | InputKeyRightTrigger;
    CHECK((platform.InputMask() & kTriggers) == kTriggers);
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    REQUIRE(SDL_PushEvent(&lost));
    platform.PollEvents();
    CHECK(platform.InputMask() == 0u);
    CHECK(platform.PressedMask() == 0u);
    lost.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    REQUIRE(SDL_PushEvent(&lost));
    platform.PollEvents();
    CHECK((platform.InputMask() & kTriggers) == kTriggers);

    REQUIRE(SDL_DetachVirtualJoystick(id));
    platform.PollEvents();
    CHECK((platform.InputMask() & kActive) == 0u);
}
#endif

TEST_CASE("platform: input action map rebind, collision eviction, and TOML round-trip") {
    InputActionMap map;
    CHECK((map.ActionMaskForKey(40u) & InputKeyConfirm) != 0u); // Return
    CHECK((map.ActionMaskForKey(9u) & InputKeyAction) != 0u);   // F

    map.RebindPrimaryKey(InputKeyConfirm, 13u); // J
    CHECK((map.ActionMaskForKey(13u) & InputKeyConfirm) != 0u);
    CHECK((map.ActionMaskForKey(40u) & InputKeyConfirm) == 0u);

    // Rebinding Action onto J evicts Confirm from J cleanly.
    map.RebindPrimaryKey(InputKeyAction, 13u);
    CHECK((map.ActionMaskForKey(13u) & InputKeyAction) != 0u);
    CHECK((map.ActionMaskForKey(13u) & InputKeyConfirm) == 0u);

    map.RebindPrimaryKey(InputKeyCancel, 49u); // Backslash needs escaping in TOML.
    const Str toml = map.SerializeToml();
    InputActionMap restored;
    REQUIRE(restored.LoadToml(toml));
    CHECK(restored.ActionMaskForKey(49u) == InputKeyCancel);
    CHECK(restored.ActionMaskForKey(13u) == map.ActionMaskForKey(13u));

    CHECK_FALSE(restored.LoadToml("[keyboard]\nconfirm = []\nconfirm = [\"Z\"]"));
    CHECK(restored.ActionMaskForKey(13u) == InputKeyAction);
    restored.ResetDefaults();
    CHECK((restored.ActionMaskForKey(40u) & InputKeyConfirm) != 0u);
}

TEST_CASE("platform: host-only playback controls are optional rebindable bindings") {
    InputActionMap map;
    CHECK(InputKeyPause == (1u << 25u));
    CHECK(InputKeyFrameStep == (1u << 26u));
    CHECK(InputKeyFastForward == (1u << 27u));
    CHECK(InputKeyScreenshot == (1u << 28u));
    CHECK(map.ActionName(InputKeyPause) == "pause");
    CHECK(map.ActionName(InputKeyFrameStep) == "frame_step");
    CHECK(map.ActionName(InputKeyFastForward) == "fast_forward");
    CHECK(map.ActionName(InputKeyScreenshot) == "screenshot");
    CHECK((map.ActionMaskForKey(19u) & InputKeyPause) != 0u);
    CHECK((map.ActionMaskForKey(55u) & InputKeyFrameStep) != 0u);
    CHECK((map.ActionMaskForKey(225u) & InputKeyFastForward) != 0u);
    CHECK((map.ActionMaskForKey(69u) & InputKeyScreenshot) != 0u);

    // Partial TOML preserves defaults for omitted host controls.
    REQUIRE(map.LoadToml("[keyboard]\nconfirm = [\"Key#40\"]\n"));
    CHECK((map.ActionMaskForKey(19u) & InputKeyPause) != 0u);

    REQUIRE(map.LoadToml("[keyboard]\npause = [\"Key#70\"]\nframe_step = []\n"
                         "fast_forward = [\"Key#71\"]\nscreenshot = [\"Key#72\"]\n"));
    CHECK(map.ActionMaskForKey(70u) == InputKeyPause);
    CHECK(map.ActionMaskForKey(71u) == InputKeyFastForward);
    CHECK(map.ActionMaskForKey(72u) == InputKeyScreenshot);
    CHECK(map.ActionMaskForKey(19u) == InputKeyNone);
    CHECK(map.ActionMaskForKey(55u) == InputKeyNone);

    map.RebindPrimaryKey(InputKeyPause, 73u);
    CHECK(map.ActionMaskForKey(73u) == InputKeyPause);
    CHECK(map.ActionMaskForKey(70u) == InputKeyNone);
}

TEST_CASE("platform: mods host key is free of quick save, reload, and module reload bindings") {
    InputActionMap map;
    CHECK(InputKeyMods == (1u << 29u));
    CHECK(map.ActionName(InputKeyMods) == "mods");
    CHECK(map.ActionMaskForKey(62u) == InputKeySave);       // F5 quick save
    CHECK(map.ActionMaskForKey(63u) == InputKeyReload);     // F6 reload mods
    CHECK(map.ActionMaskForKey(64u) == InputKeyReloadGame); // F7 reload module
    CHECK(map.ActionMaskForKey(67u) == InputKeyMods);       // F10 mods overlay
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

    InputActionMap partial;
    REQUIRE(partial.LoadToml("[keyboard]\nconfirm = [\"Key#13\"]\n"));
    CHECK(partial.ActionMaskForKey(62u) == InputKeySave);
    CHECK(partial.ActionMaskForKey(67u) == InputKeyMods);

    for (const auto& [bit, name] : map.SummaryLabels()) {
        (void)name;
        CHECK(bit != InputKeyMods);
    }
}

TEST_CASE("platform: polling file watcher classifies and recursively detects mod scripts, textures, and locales") {
    using namespace core;

    CHECK(io::ClassifyWatchedPath("scripts/control.luau") == io::WatchAssetKind::Script);
    CHECK(io::ClassifyWatchedPath("textures/hero.png") == io::WatchAssetKind::Texture);
    CHECK(io::ClassifyWatchedPath("locales/en.toml") == io::WatchAssetKind::Locale);
    CHECK(io::ClassifyWatchedPath("data/items.toml") == io::WatchAssetKind::Data);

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

    auto watcher = MakePollingFileWatcher(0u);
    REQUIRE(watcher->WatchDirectory(root.string()));
    CHECK(watcher->PollChanges().empty());

    // Modify script and create texture.
    {
        std::ofstream(root / "scripts/control.luau") << "return 2 -- edited\n";
        std::ofstream(root / "hero.png", std::ios::binary) << "PNGDATA";
    }
    const auto changes = watcher->PollChanges();
    REQUIRE(changes.size() == 2u);
    bool saw_script = false;
    bool saw_tex = false;
    for (const auto& ev : changes) {
        if (ev.path == "scripts/control.luau" && ev.kind == io::WatchAssetKind::Script && !ev.removed)
            saw_script = true;
        if (ev.path == "hero.png" && ev.kind == io::WatchAssetKind::Texture && !ev.removed) saw_tex = true;
    }
    CHECK(saw_script);
    CHECK(saw_tex);

    // Remove locale file.
    fs::remove(root / "locales/en.toml");
    const auto removed = watcher->PollChanges();
    REQUIRE(removed.size() == 1u);
    CHECK(removed[0].path == "locales/en.toml");
    CHECK(removed[0].kind == io::WatchAssetKind::Locale);
    CHECK(removed[0].removed);

    // Debounced watcher suppresses changes until the interval elapses.
    auto debounced = MakePollingFileWatcher(60'000u);
    REQUIRE(debounced->WatchDirectory(root.string()));
    {
        std::ofstream(root / "debounced.luau") << "return 3\n";
    }
    CHECK(debounced->PollChanges().empty());

    debounced->Stop();
    watcher->Stop();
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
    REQUIRE(watcher.WatchDirectory(root_a.string()));
    REQUIRE(watcher.WatchDirectory(root_b.string()));
    CHECK(watcher.PollChanges().empty());

    // The same relative filename in another root must not mask changes in this root.
    {
        std::ofstream(root_b / "scripts/shared.luau") << "return 22\n";
    }
    const auto single = watcher.PollChanges();
    REQUIRE(single.size() == 1u);
    const Str path_a = (root_a / "scripts/shared.luau").string();
    const Str path_b = (root_b / "scripts/shared.luau").string();
    CHECK(single[0].path == path_b);
    CHECK(single[0].kind == io::WatchAssetKind::Script);

    {
        std::ofstream(root_a / "scripts/shared.luau") << "return 333\n";
        std::ofstream(root_b / "scripts/shared.luau") << "return 4444\n";
    }
    const auto both = watcher.PollChanges();
    REQUIRE(both.size() == 2u);
    CHECK(both[0].path == (path_a < path_b ? path_a : path_b));
    CHECK(both[1].path == (path_a < path_b ? path_b : path_a));

    fs::remove(root_b / "scripts/shared.luau");
    const auto removed = watcher.PollChanges();
    REQUIRE(removed.size() == 1u);
    CHECK(removed[0].path == path_b);
    CHECK(removed[0].removed);

    watcher.Stop();
    {
        std::ofstream(root_a / "scripts/shared.luau") << "return 55555\n";
    }
    CHECK(watcher.PollChanges().empty());

    // Factory watchers stay relative and isolate identically named files per root.
    {
        std::ofstream(root_b / "scripts/shared.luau") << "return 55555\n";
    }
    auto relative = MakePollingFileWatcher(0u);
    REQUIRE(relative->WatchDirectory(root_a.string()));
    REQUIRE(relative->WatchDirectory(root_b.string()));
    CHECK(relative->PollChanges().empty());
    {
        std::ofstream(root_b / "scripts/shared.luau") << "return 666666\n";
    }
    const auto relative_changes = relative->PollChanges();
    REQUIRE(relative_changes.size() == 1u);
    CHECK(relative_changes[0].path == "scripts/shared.luau");

    relative->Stop();
    fs::remove_all(base);
}

TEST_CASE("platform: package module defaults preserve UTF-8 paths and reject NUL") {
    namespace fs = std::filesystem;
    using core::PathFromUtf8;
    using core::PathToUtf8;
    constexpr StrView kName = "\xE6\xB8\xAC\xE8\xA9\xA6"; // 測試

    const fs::path program = fs::temp_directory_path() / "package" / "bin" / "player";
    const Str relative = Str{"sub/game_"} + Str{kName};
    const Str resolved = ResolveDefaultModulePath(relative, PathToUtf8(program));
    REQUIRE_FALSE(resolved.empty());
    CHECK(StrView{resolved}.find(kName) != StrView::npos);

    fs::path base = program.parent_path();
#if defined(ENGINE_HAS_SDL3)
    if (const char* dir = SDL_GetBasePath(); dir && *dir) base = PathFromUtf8(dir);
#endif
    CHECK(PathFromUtf8(resolved) == (base / ".." / "lib" / PathFromUtf8(relative)).lexically_normal());

    const Str absolute = PathToUtf8(fs::temp_directory_path() / PathFromUtf8(relative));
    CHECK(ResolveDefaultModulePath(absolute, PathToUtf8(program)) == absolute);

    Str embedded_nul = relative;
    embedded_nul.push_back('\0');
    CHECK(ResolveDefaultModulePath(StrView{embedded_nul.data(), embedded_nul.size()}, PathToUtf8(program)).empty());
}

TEST_CASE("platform: polling watcher preserves UTF-8 paths and rejects NUL roots") {
    namespace fs = std::filesystem;
    using core::PathFromUtf8;
    using core::PathToUtf8;
    constexpr StrView kName = "\xE6\xB8\xAC\xE8\xA9\xA6"; // 測試

    const Str tag = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path root = fs::temp_directory_path() / PathFromUtf8("openbof_watch_utf8_" + tag + "_" + Str{kName});
    const fs::path script = root / PathFromUtf8("scripts/control_" + Str{kName} + ".luau");
    const fs::path note = root / PathFromUtf8("note_" + Str{kName} + ".toml");
    fs::create_directories(script.parent_path());
    {
        std::ofstream(script) << "return 1\n";
    }

    auto watcher = MakePollingFileWatcher(0u);
    constexpr char kBadRoot[] = "bad\0root";
    CHECK_FALSE(watcher->WatchDirectory(StrView{kBadRoot, sizeof(kBadRoot) - 1}));
    REQUIRE(watcher->WatchDirectory(PathToUtf8(root)));
    CHECK(watcher->PollChanges().empty());

    {
        std::ofstream(script) << "return 22\n";
        std::ofstream(note) << "value = 1\n";
    }
    const auto changes = watcher->PollChanges();
    REQUIRE(changes.size() == 2u);
    const Str script_relative = "scripts/control_" + Str{kName} + ".luau";
    const Str note_relative = "note_" + Str{kName} + ".toml";
    bool saw_script = false;
    bool saw_note = false;
    for (const auto& ev : changes) {
        if (ev.path == script_relative) {
            CHECK(ev.kind == io::WatchAssetKind::Script);
            CHECK_FALSE(ev.removed);
            saw_script = true;
        }
        if (ev.path == note_relative) {
            CHECK(ev.kind == io::WatchAssetKind::Data);
            CHECK_FALSE(ev.removed);
            saw_note = true;
        }
    }
    CHECK(saw_script);
    CHECK(saw_note);
    watcher->Stop();

    PollFileWatcher full;
    REQUIRE(full.WatchDirectory(PathToUtf8(root)));
    {
        std::ofstream(script) << "return 333\n";
    }
    const auto touched = full.PollChanges();
    REQUIRE(touched.size() == 1u);
    CHECK(touched[0].path == PathToUtf8(root / PathFromUtf8(script_relative)));
    CHECK(StrView{touched[0].path}.find(kName) != StrView::npos);
    CHECK_FALSE(touched[0].removed);
    full.Stop();
    fs::remove_all(root);
}

} // namespace
