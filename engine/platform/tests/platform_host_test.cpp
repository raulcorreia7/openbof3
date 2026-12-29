#include <engine/platform/platform.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <vector>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

using namespace core;

namespace {

bool HasEvent(const std::vector<io::FileChangeEvent>& list, StrView target, bool removed) {
    return std::ranges::any_of(
        list, [&](const io::FileChangeEvent& ev) { return ev.path == target && ev.removed == removed; });
}

void AppendNotifyRecord(std::vector<u8>& buf, u32 next_off, u32 action, u32 name_bytes, std::u16string_view name) {
    const usize start = buf.size();
    const usize raw = 12u + name.size() * sizeof(char16_t);
    buf.resize(start + std::max<usize>(next_off, raw), 0u);
    std::memcpy(buf.data() + start, &next_off, sizeof(u32));
    std::memcpy(buf.data() + start + 4u, &action, sizeof(u32));
    std::memcpy(buf.data() + start + 8u, &name_bytes, sizeof(u32));
    if (!name.empty()) std::memcpy(buf.data() + start + 12u, name.data(), name.size() * sizeof(char16_t));
}

} // namespace

TEST_CASE("platform::FileWatcher detects create, modify, nested subdir, and delete with OS-native backend") {
    const fixtures::TemporaryDirectory tmp;
    const auto dir = tmp.Path();
    platform::FileWatcher watcher(0u);
    CHECK(watcher.WatchDirectory(dir.string()));
#if defined(__linux__)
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
    (void)dev.Open({.sample_rate = 48000u, .channels = 2u, .max_block_frames = 256u}, cb, &amp);
    std::vector<f32> buf(512u, 0.0f);
    dev.PullFrames(buf.data(), 256u);
    CHECK(buf.back() == doctest::Approx(0.5f));
    CHECK(dev.FramesDelivered() == 256u);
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
    AppendNotifyRecord(valid_buf, (12u + n1_b + 3u) & ~3u, 3u, n1_b, n1);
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
    for (const BadRec tc : std::array<BadRec, 4>{
             {{0u, 64u, u"ok", 0u}, {0u, 3u, u"ab", 0u}, {4u, 4u, u"ab", 0u}, {999u, 4u, u"ab", 16u}}}) {
        std::vector<u8> bad;
        AppendNotifyRecord(bad, tc.next, 3u, tc.name_bytes, tc.name);
        if (tc.trunc > 0u) bad.resize(tc.trunc);
        events.clear();
        CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(bad, 100u, events));
    }

    const fixtures::TemporaryDirectory tmp;
    fixtures::WriteTextFile(tmp.Path() / "kept.luau", "return 1\n");
    fixtures::WriteTextFile(tmp.Path() / "added.luau", "return 2\n");
    std::vector<Str> known{"gone.luau", "kept.luau"};
    events.clear();
    platform::internal::RescanWatchedRoot(tmp.Path().string(), 200u, known, events);
    CHECK(HasEvent(events, "kept.luau", false));
    CHECK(HasEvent(events, "added.luau", false));
    CHECK(HasEvent(events, "gone.luau", true));
    CHECK(known == std::vector<Str>{"added.luau", "kept.luau"});
}

#if defined(ENGINE_HAS_SDL3)
TEST_CASE("platform::SdlWindowHost lifecycle, synthetic events, resize, refcount, and virtual gamepad") {
    platform::SdlWindowHost host;
    REQUIRE(host.Initialize({.title = "Platform Host Test", .width = 640u, .height = 360u, .headless = false}));
    REQUIRE(host.NativeWindow() != nullptr);
    CHECK_FALSE(host.ShouldClose());
    CHECK((host.FramebufferSize().x == 640u && host.FramebufferSize().y == 360u));

    auto push = [&](SDL_Event ev) {
        REQUIRE(SDL_PushEvent(&ev));
        host.PollEvents();
    };
    SDL_Event key_ev{};
    key_ev.type = SDL_EVENT_KEY_DOWN;
    key_ev.key.scancode = SDL_SCANCODE_RETURN;
    key_ev.key.down = true;
    push(key_ev);
    CHECK(host.IsKeyDown(static_cast<u32>(SDL_SCANCODE_RETURN)));

    SDL_Event resize{};
    resize.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
    resize.window.data1 = 3440;
    resize.window.data2 = 1440;
    push(resize);
    CHECK(
        (host.CurrentDisplayMetrics().drawable_width == 3440 && host.CurrentDisplayMetrics().drawable_height == 1440));

    SDL_Event quit_ev{};
    quit_ev.type = SDL_EVENT_QUIT;
    push(quit_ev);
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
    auto* pad = SDL_GetGamepadFromID(id);
    REQUIRE(pad != nullptr);
    auto* stick = SDL_GetGamepadJoystick(pad);
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 30000));
    gp_host.PollEvents();
    const auto gp = gp_host.CurrentGamepadState();
    CHECK((gp.buttons_down_mask & (u64{1u} << static_cast<u32>(platform::GamepadButton::South))) != 0u);
    CHECK(gp.left_stick.x > 0.8f);
    REQUIRE(SDL_DetachVirtualJoystick(id));
    gp_host.PollEvents();
    CHECK(gp_host.CurrentGamepadState().buttons_down_mask == 0u);
}
#endif
