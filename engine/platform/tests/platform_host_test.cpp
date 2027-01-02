#include <engine/platform/platform.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <initializer_list>
#include <vector>

#ifdef ENGINE_HAS_SDL3
  #include <SDL3/SDL.h>
#endif

using namespace core;

namespace {

bool HasEvent(const std::vector<io::FileChangeEvent>& list, StrView target, bool removed) {
    return std::ranges::any_of(
        list, [&](const io::FileChangeEvent& ev) { return ev.path == target && ev.removed == removed; });
}

constexpr u32 kNotifyHeaderBytes = 3u * sizeof(u32);

void AppendNotifyRecord(std::vector<u8>& buf, u32 next_off, u32 action, u32 name_bytes, std::u16string_view name) {
    const std::array header{next_off, action, name_bytes};
    const usize start = buf.size();
    const usize actual_bytes = name.size() * sizeof(char16_t);
    buf.resize(start + std::max<usize>(next_off, kNotifyHeaderBytes + actual_bytes), 0u);
    std::memcpy(buf.data() + start, header.data(), kNotifyHeaderBytes);
    if (!name.empty()) std::memcpy(buf.data() + start + kNotifyHeaderBytes, name.data(), actual_bytes);
}

} // namespace

TEST_CASE("platform::FileWatcher detects create, modify, nested subdir, and delete with OS-native backend") {
    const fixtures::TemporaryDirectory tmp;
    const auto dir = tmp.Path();
    platform::FileWatcher watcher(0u);
    CHECK(watcher.WatchDirectory(dir.string()));
#ifdef __linux__
    CHECK(platform::FileWatcher::BackendName() == "inotify");
#endif

    const auto script = dir / "control.luau";
    fixtures::WriteTextFile(script, "return 1\n");
    CHECK(HasEvent(watcher.PollChanges(), "control.luau", false));

    fixtures::WriteTextFile(script, "return 2\n");
    CHECK(HasEvent(watcher.PollChanges(), "control.luau", false));

    fixtures::WriteTextFile(dir / "a/b/c/nested.luau", "return 3\n");
    CHECK(HasEvent(watcher.PollChanges(), "a/b/c/nested.luau", false));

    std::error_code ec;
    std::filesystem::remove(script, ec);
    CHECK(HasEvent(watcher.PollChanges(), "control.luau", true));
    watcher.Stop();

    CHECK(platform::OpenDirectoryWatcher(dir.string(), 0u) != nullptr);
    CHECK(platform::OpenDirectoryWatcher((dir / "does_not_exist").string(), 0u) == nullptr);
}

TEST_CASE("platform::AudioOutputDevice pulls frames and HeadlessWindowHost lifecycle") {
    f32 amp = 0.5f;
    auto cb = [](void* ud, f32* out, u32 frames, u32 channels) noexcept {
        std::fill_n(out, static_cast<usize>(frames) * channels, *static_cast<const f32*>(ud));
    };
    platform::AudioOutputDevice dev;
    constexpr platform::AudioDeviceConfig kConfig{.sample_rate = 48000u, .channels = 2u, .max_block_frames = 256u};
    (void)dev.Open(kConfig, cb, &amp);
    std::array<f32, kConfig.max_block_frames * kConfig.channels> buf{};
    dev.PullFrames(buf.data(), kConfig.max_block_frames);
    CHECK(buf.back() == doctest::Approx(0.5f));
    CHECK(dev.FramesDelivered() == kConfig.max_block_frames);
    dev.Close();

    platform::HeadlessWindowHost host;
    CHECK(host.Initialize({.width = 640u, .height = 480u}));
    CHECK_FALSE(host.ShouldClose());
    CHECK(host.FramebufferSize().x == 640u);
    CHECK(host.FramebufferSize().y == 480u);
    host.PollEvents();
    host.Shutdown();
    CHECK(host.ShouldClose());
}

TEST_CASE("platform::FileWatcher Win32 notify parser bounds checks and overflow rescan") {
    std::vector<u8> valid_buf;
    const std::u16string n1 = u"sub\\a.luau";
    const std::u16string n2 = u"b.png";
    const u32 n1_b = static_cast<u32>(n1.size() * sizeof(char16_t));
    const u32 n2_b = static_cast<u32>(n2.size() * sizeof(char16_t));
    constexpr u32 kAlignmentMask = sizeof(u32) - 1u;
    constexpr u32 kActionModified = 3u;
    AppendNotifyRecord(valid_buf, (kNotifyHeaderBytes + n1_b + kAlignmentMask) & ~kAlignmentMask, kActionModified, n1_b,
                       n1);
    AppendNotifyRecord(valid_buf, 0u, 2u, n2_b, n2);

    std::vector<io::FileChangeEvent> events;
    REQUIRE(platform::internal::ParseWin32NotifyBuffer(valid_buf, 100u, events));
    REQUIRE(events.size() == 2u);
    CHECK((events[0].path == "sub/a.luau" && !events[0].removed && events[0].kind == io::WatchAssetKind::Script));
    CHECK((events[1].path == "b.png" && events[1].removed && events[1].kind == io::WatchAssetKind::Texture));

    // Reject truncated header, OOB name, odd UTF-16 byte count, short step, and OOB step.
    CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(std::vector<u8>(8u, 0u), 100u, events));
    struct BadRec {
        u32 next;
        u32 name_bytes;
        std::u16string_view name;
        usize trunc;
    };
    constexpr std::array kBadRecords{
        BadRec{0u, 64u, u"ok", 0u},
        BadRec{0u, 3u, u"ab", 0u},
        BadRec{4u, 4u, u"ab", 0u},
        BadRec{999u, 4u, u"ab", 16u},
    };
    for (const BadRec tc : kBadRecords) {
        std::vector<u8> bad;
        AppendNotifyRecord(bad, tc.next, kActionModified, tc.name_bytes, tc.name);
        if (tc.trunc > 0u) bad.resize(tc.trunc);
        events.clear();
        CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(bad, 100u, events));
    }

    const fixtures::TemporaryDirectory tmp;
    fixtures::WriteTextFile(tmp.Path() / "kept.luau", "return 1\n");
    fixtures::WriteTextFile(tmp.Path() / "added.luau", "return 2\n");
    std::vector<Str> known{"gone.luau", "kept.luau"};
    events.clear();
    constexpr u64 kRescanTimeNs = 200u;
    platform::internal::RescanWatchedRoot(tmp.Path().string(), kRescanTimeNs, known, events);
    CHECK(HasEvent(events, "kept.luau", false));
    CHECK(HasEvent(events, "added.luau", false));
    CHECK(HasEvent(events, "gone.luau", true));
    CHECK(known == std::vector<Str>{"added.luau", "kept.luau"});
}

#ifdef ENGINE_HAS_SDL3
TEST_CASE("platform::SdlWindowHost owns the initial modifier chord through repeat and release") {
    platform::SdlWindowHost host;
    REQUIRE(host.Initialize({}));
    const auto press = [&](SDL_Scancode code, SDL_Keymod mod, bool repeat = false, bool down = true) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = code;
        event.key.down = down;
        event.key.mod = mod;
        event.key.repeat = repeat;
        REQUIRE(SDL_PushEvent(&event));
        host.PollEvents();
    };
    constexpr u32 kEditor = platform::kKeyCtrl | SDL_SCANCODE_F12;
    press(SDL_SCANCODE_F12, SDL_KMOD_CTRL);
    CHECK(host.IsChordDown(kEditor));
    press(SDL_SCANCODE_F12, SDL_KMOD_NONE, true);
    CHECK(host.IsChordDown(kEditor));
    CHECK_FALSE(host.IsChordDown(SDL_SCANCODE_F12));
    press(SDL_SCANCODE_F12, SDL_KMOD_NONE, false, false);
    CHECK_FALSE(host.IsChordDown(kEditor));
    press(SDL_SCANCODE_LSHIFT, SDL_KMOD_LSHIFT);
    press(SDL_SCANCODE_W, SDL_KMOD_LSHIFT);
    CHECK(host.IsChordDown(SDL_SCANCODE_LSHIFT));
    CHECK(host.IsChordDown(SDL_SCANCODE_W));
    press(SDL_SCANCODE_TAB, SDL_KMOD_LSHIFT);
    CHECK_FALSE(host.IsChordDown(SDL_SCANCODE_LSHIFT));
    CHECK(host.IsChordDown(platform::kKeyShift | SDL_SCANCODE_TAB));
}

TEST_CASE("platform::SdlWindowHost preserves key repeat policy and clears queued input on focus loss") {
    platform::SdlWindowHost host;
    REQUIRE(host.Initialize({}));

    const auto push = [&](std::initializer_list<SDL_Event> events) {
        for (auto event : events) REQUIRE(SDL_PushEvent(&event));
        host.PollEvents();
    };
    SDL_Event key_ev{};
    key_ev.type = SDL_EVENT_KEY_DOWN;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = true;
    push({key_ev});
    constexpr u32 kReturn = SDL_SCANCODE_RETURN;
    CHECK(host.IsKeyDown(kReturn));
    CHECK(host.FramePressedKeys() == std::vector<u32>{kReturn});
    key_ev.key.repeat = true;
    push({key_ev});
    CHECK(host.FramePressedKeys().empty());
    CHECK(host.DrainPressedScancodes() == std::vector<u32>{kReturn});

    host.SetTextInputEnabled(true);
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.text = "abc";
    push({text, key_ev});
    CHECK(host.TakeTextInput() == "abc");
    CHECK(host.DrainPressedScancodes() == std::vector<u32>{kReturn});
    CHECK(host.FramePressedKeys().empty());

    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.button = SDL_BUTTON_LEFT;
    button.button.down = true;
    push({button});
    CHECK(host.CurrentMouseState().held_buttons == platform::kMouseButtonLeft);
    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    key_ev.key.repeat = false;
    push({key_ev, text, focus, button, text, key_ev});
    CHECK_FALSE(host.IsKeyDown(kReturn));
    CHECK(host.CurrentMouseState().held_buttons == 0u);
    CHECK(host.TakeTextInput().empty());
    CHECK(host.FramePressedKeys().empty());
    CHECK(host.DrainPressedScancodes().empty());
    focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    push({focus, key_ev});
    CHECK(host.IsKeyDown(kReturn));
}

TEST_CASE("platform::SdlWindowHost lifecycle, resize, and refcount") {
    platform::SdlWindowHost host;
    REQUIRE(host.Initialize({.title = "Platform Host Test", .width = 640u, .height = 360u, .headless = false}));
    REQUIRE(host.NativeWindow() != nullptr);
    CHECK_FALSE(host.ShouldClose());
    CHECK((host.FramebufferSize().x == 640u && host.FramebufferSize().y == 360u));

    constexpr SDL_Point kWideSize{3440, 1440};
    SDL_Event resize{};
    resize.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
    resize.window.data1 = kWideSize.x;
    resize.window.data2 = kWideSize.y;
    REQUIRE(SDL_PushEvent(&resize));
    host.PollEvents();
    const auto metrics = host.CurrentDisplayMetrics();
    CHECK((metrics.drawable_width == kWideSize.x && metrics.drawable_height == kWideSize.y));

    SDL_Event quit_ev{};
    quit_ev.type = SDL_EVENT_QUIT;
    REQUIRE(SDL_PushEvent(&quit_ev));
    host.PollEvents();
    CHECK(host.ShouldClose());
    host.Shutdown();
    CHECK(host.NativeWindow() == nullptr);

    {
        platform::SdlWindowHost first;
        platform::SdlWindowHost second;
        REQUIRE(first.Initialize({}));
        REQUIRE(second.Initialize({}));
        first.Shutdown();
        REQUIRE(SDL_WasInit(SDL_INIT_VIDEO) == SDL_INIT_VIDEO);
        CHECK(SDL_GetWindowID(static_cast<SDL_Window*>(second.NativeWindow())) != 0u);
    }
}

TEST_CASE("platform::SdlWindowHost switches input prompts without suppressing the next press as a reconnect") {
    platform::SdlWindowHost gp_host;
    REQUIRE(gp_host.Initialize({}));
    SDL_VirtualJoystickDesc jdesc;
    SDL_INIT_INTERFACE(&jdesc);
    jdesc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    jdesc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    jdesc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    const auto id = SDL_AttachVirtualJoystick(&jdesc);
    REQUIRE(id != 0);
    gp_host.PollEvents();
    const auto connected = gp_host.GamepadGeneration();
    auto* pad = SDL_GetGamepadFromID(id);
    REQUIRE(pad != nullptr);
    auto* stick = SDL_GetGamepadJoystick(pad);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 30000));
    gp_host.PollEvents();
    const auto gp = gp_host.CurrentGamepadState();
    CHECK((gp.buttons_down_mask & (u64{1u} << static_cast<u32>(platform::GamepadButton::South))) != 0u);
    constexpr f32 kMinStickTravel = 0.8f;
    CHECK(gp.left_stick.x > kMinStickTravel);
    CHECK(gp_host.SouthButtonLabel().has_value());
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, false));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 0));
    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.down = true;
    key.key.scancode = SDL_SCANCODE_W;
    REQUIRE(SDL_PushEvent(&key));
    gp_host.PollEvents();
    CHECK_FALSE(gp_host.SouthButtonLabel().has_value());
    CHECK(gp_host.GamepadGeneration() == connected);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    gp_host.PollEvents();
    CHECK(gp_host.SouthButtonLabel().has_value());
    CHECK(gp_host.GamepadGeneration() == connected);
    REQUIRE(SDL_DetachVirtualJoystick(id));
    gp_host.PollEvents();
    CHECK_FALSE(gp_host.SouthButtonLabel().has_value());
    CHECK(gp_host.GamepadGeneration() != connected);
    CHECK(gp_host.CurrentGamepadState().buttons_down_mask == 0u);
}
#endif
