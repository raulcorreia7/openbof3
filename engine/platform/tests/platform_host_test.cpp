#include <algorithm>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <platform/platform.hpp>
#include <vector>

using namespace core;
using namespace core::literals;

namespace {

constexpr u32 kCustomScancode = 71u;
constexpr u32 kConfirmScancode = 40u;
constexpr u32 kTestBlockFrames = 256u;
constexpr u32 kTestSampleRate = 48000u;
constexpr u32 kTestChannels = 2u;
constexpr f32 kHotSignalAmplitude = 0.95f;
constexpr f32 kDeadzoneInside = 0.10f;
constexpr f32 kDeadzoneOutside = 0.75f;
constexpr f32 kTriggerActive = 0.80f;
constexpr f64 kRepeatDelaySec = 0.20;
constexpr f64 kRepeatIntervalSec = 0.05;
constexpr f64 kFrameDtSec = 0.06;

struct TempDirGuard {
    std::filesystem::path dir;
    explicit TempDirGuard(StrView suffix) {
        dir = std::filesystem::temp_directory_path() / ("openbof_platform_test_" + Str{suffix});
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

void WriteTextFile(const std::filesystem::path& path, StrView text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
}

} // namespace

TEST_CASE("platform::InputController supports custom mod actions, look axes, triggers, and released/repeated masks") {
    platform::InputController input;
    input.SetRepeatTiming(kRepeatDelaySec, kRepeatIntervalSec);

    const StrID custom_action = "mod.dash"_id;
    CHECK(input.RegisterAction(custom_action, "mod.dash"));
    CHECK(input.HasAction(custom_action));
    input.BindKey(custom_action, kCustomScancode);

    // Frame 1: press custom action + confirm + analog sticks & triggers.
    input.BeginFrame();
    input.SetKeyState(kCustomScancode, true, false);
    input.SetKeyState(kConfirmScancode, true, false);
    input.SetAnalogAxes(Vec2{kDeadzoneInside, 0.0f}, Vec2{kDeadzoneOutside, -kDeadzoneOutside}, kTriggerActive, 0.0f);
    input.EndFrame(kFrameDtSec);

    CHECK(input.IsPressed(custom_action));
    CHECK(input.IsDown(custom_action));
    CHECK_FALSE(input.IsReleased(custom_action));
    CHECK_FALSE(input.IsRepeated(custom_action));
    CHECK(input.IsDown("left_trigger"_id));
    CHECK_FALSE(input.IsDown("right_trigger"_id));
    CHECK(input.MoveAxes().x == doctest::Approx(0.0f));
    CHECK(input.LookX() > 0.0f);
    CHECK(input.LookY() < 0.0f);
    CHECK(input.LeftTrigger() == doctest::Approx(kTriggerActive));
    CHECK(input.RightTrigger() == doctest::Approx(0.0f));
    CHECK(input.PressedMask() != 0u);
    CHECK(input.ReleasedMask() == 0u);

    // Hold across several frames to trigger software key repeat.
    bool saw_repeat = false;
    u32 repeated_mask_seen = 0u;
    constexpr i32 kHoldFrames = 6;
    for (i32 i = 0; i < kHoldFrames; ++i) {
        input.BeginFrame();
        input.EndFrame(kFrameDtSec);
        if (input.IsRepeated(custom_action)) saw_repeat = true;
        repeated_mask_seen |= input.RepeatedMask();
    }
    CHECK(saw_repeat);
    CHECK(repeated_mask_seen != 0u);

    // Release keys and verify released edges + released_mask.
    input.BeginFrame();
    input.SetKeyState(kCustomScancode, false, false);
    input.SetKeyState(kConfirmScancode, false, false);
    input.EndFrame(kFrameDtSec);

    CHECK_FALSE(input.IsDown(custom_action));
    CHECK(input.IsReleased(custom_action));
    CHECK(input.ReleasedMask() != 0u);

    // TOML round-trip preserves custom mod action binding.
    const Str toml = input.SerializeToml();
    CHECK(toml.find("mod.dash") != Str::npos);
    platform::InputController loaded;
    CHECK(loaded.LoadToml(toml));
    CHECK(loaded.HasAction(custom_action));
}

TEST_CASE("platform::FileWatcher detects create, modify, nested subdir, and delete with OS-native backend") {
    TempDirGuard tmp("watcher");
    platform::FileWatcher watcher(0u);
    CHECK(watcher.WatchDirectory(tmp.dir.string()));
#if defined(__linux__)
    CHECK(platform::FileWatcher::BackendName() == "inotify");
#endif

    const auto has_path = [](const std::vector<io::FileChangeEvent>& list, StrView target, bool removed) {
        return std::ranges::any_of(
            list, [&](const io::FileChangeEvent& ev) { return ev.path == target && ev.removed == removed; });
    };

    const auto script_path = tmp.dir / "control.luau";
    WriteTextFile(script_path, "return 1\n");
    auto events = watcher.PollChanges();
    CHECK(has_path(events, "control.luau", false));

    WriteTextFile(script_path, "return 2\n");
    events = watcher.PollChanges();
    CHECK(has_path(events, "control.luau", false));

    // Nested subdirectory created dynamically must retain the watched root for exact relative paths.
    std::error_code ec;
    const auto nested_dir = tmp.dir / "a" / "b" / "c";
    std::filesystem::create_directories(nested_dir, ec);
    const auto nested_file = nested_dir / "nested.luau";
    WriteTextFile(nested_file, "return 3\n");
    events = watcher.PollChanges();
    CHECK(has_path(events, "a/b/c/nested.luau", false));

    WriteTextFile(nested_file, "return 4\n");
    events = watcher.PollChanges();
    CHECK(has_path(events, "a/b/c/nested.luau", false));

    const auto deeper_dir = nested_dir / "d";
    std::filesystem::create_directories(deeper_dir, ec);
    const auto deeper_file = deeper_dir / "deep.txt";
    WriteTextFile(deeper_file, "deep\n");
    events = watcher.PollChanges();
    CHECK(has_path(events, "a/b/c/d/deep.txt", false));

    std::filesystem::remove(script_path, ec);
    events = watcher.PollChanges();
    CHECK(has_path(events, "control.luau", true));

    watcher.Stop();

    auto opened = platform::OpenDirectoryWatcher(tmp.dir.string(), 0u);
    REQUIRE(opened != nullptr);
    CHECK(platform::OpenDirectoryWatcher((tmp.dir / "does_not_exist").string(), 0u) == nullptr);

    auto debounced = platform::MakeNativeFileWatcher(60'000u);
    REQUIRE(debounced->WatchDirectory(tmp.dir.string()));
    WriteTextFile(tmp.dir / "debounced.luau", "return 5\n");
    CHECK(debounced->PollChanges().empty());
    debounced->Stop();
}

TEST_CASE("platform::AudioOutputDevice and DynamicRangeCompressor attenuate hot signals cleanly") {
    struct SineGen {
        f32 amp = kHotSignalAmplitude;
    } gen;

    auto cb = [](void* ud, f32* out, u32 frames, u32 channels) noexcept {
        const auto* g = static_cast<const SineGen*>(ud);
        for (u32 f = 0u; f < frames; ++f) {
            for (u32 c = 0u; c < channels; ++c) {
                out[static_cast<usize>(f) * channels + c] = g->amp;
            }
        }
    };

    platform::AudioDeviceConfig cfg{};
    cfg.sample_rate = kTestSampleRate;
    cfg.channels = kTestChannels;
    cfg.max_block_frames = kTestBlockFrames;
    cfg.drc.enabled = true;
    cfg.drc.threshold_db = -12.0f;
    cfg.drc.ratio = 8.0f;

    platform::AudioOutputDevice dev;
    // Open may return true under dummy SDL audio or false when SDL is absent; PullFrames always works after config.
    (void)dev.Open(cfg, cb, &gen);

    std::vector<f32> buf(static_cast<usize>(kTestBlockFrames) * kTestChannels, 0.0f);
    // Warm up envelope then inspect attenuated steady-state tail.
    constexpr i32 kWarmupBlocks = 8;
    for (i32 i = 0; i < kWarmupBlocks; ++i) {
        dev.PullFrames(buf.data(), kTestBlockFrames);
    }
    const f32 tail_sample = buf.back();
    CHECK(tail_sample > 0.0f);
    CHECK(tail_sample < kHotSignalAmplitude);
    CHECK(dev.FramesDelivered() == static_cast<u64>(kWarmupBlocks) * kTestBlockFrames);
    dev.Close();
}

TEST_CASE("platform::HeadlessWindowHost initializes and shuts down cleanly") {
    platform::HeadlessWindowHost host;
    platform::WindowDesc desc{};
    desc.width = 640u;
    desc.height = 480u;
    CHECK(host.Initialize(desc));
    CHECK_FALSE(host.ShouldClose());
    CHECK(host.FramebufferSize().x == 640u);
    CHECK(host.FramebufferSize().y == 480u);
    host.PollEvents();
    host.Shutdown();
    CHECK(host.ShouldClose());
}

TEST_CASE("platform::InputController ResetDefaults provides universal PC + gamepad bindings and 60Hz repeat") {
    platform::InputController input;

    // Verify default 60Hz menu repeat cadence (15/60 = 0.25s initial delay, 4/60 = 0.0666667s repeat interval).
    CHECK(platform::kDefaultRepeatDelaySec == doctest::Approx(15.0 / 60.0));
    CHECK(platform::kDefaultRepeatIntervalSec == doctest::Approx(4.0 / 60.0));

    // Keyboard bindings: J (13) -> confirm, LShift (225) -> cancel, C (6) -> action, R (21) -> leader,
    // PageUp (75) -> rotate_left, PageDown (78) -> rotate_right, V (25) -> aux_north, N (17) -> select.
    input.BeginFrame();
    input.SetKeyState(13u, true, false);
    input.SetKeyState(225u, true, false);
    input.SetKeyState(6u, true, false);
    input.SetKeyState(21u, true, false);
    input.SetKeyState(75u, true, false);
    input.SetKeyState(78u, true, false);
    input.SetKeyState(25u, true, false);
    input.SetKeyState(17u, true, false);
    input.EndFrame(1.0 / 60.0);

    CHECK(input.IsPressed("confirm"_id));
    CHECK(input.IsPressed("cancel"_id));
    CHECK(input.IsPressed("action"_id));
    CHECK(input.IsPressed("leader"_id));
    CHECK(input.IsPressed("rotate_left"_id));
    CHECK(input.IsPressed("rotate_right"_id));
    CHECK(input.IsPressed("aux_north"_id));
    CHECK(input.IsPressed("select"_id));

    // Gamepad bindings: WEST (2) -> action AND aux_west, BACK (4) -> select AND leader, triggers -> leader.
    input.ClearAllInputs();
    input.BeginFrame();
    input.SetGamepadButtonState(2u, true);
    input.SetGamepadButtonState(4u, true);
    input.SetAnalogAxes(Vec2{0.0f, 0.0f}, Vec2{0.8f, -0.5f}, 0.0f, 0.9f);
    input.EndFrame(1.0 / 60.0);

    CHECK(input.IsDown("action"_id));
    CHECK(input.IsDown("aux_west"_id));
    CHECK(input.IsDown("select"_id));
    CHECK(input.IsDown("leader"_id));
    CHECK(input.IsDown("right_trigger"_id));
    CHECK(input.LookX() > 0.0f);
    CHECK(input.LookY() < 0.0f);
    CHECK(input.RightTrigger() == doctest::Approx(0.9f));

    // Verify 60Hz repeat fires after 15 frames + 4 frames.
    input.ClearAllInputs();
    input.BeginFrame();
    input.SetKeyState(82u, true, false); // Up arrow
    input.EndFrame(1.0 / 60.0);
    CHECK(input.IsPressed("up"_id));
    CHECK_FALSE(input.IsRepeated("up"_id));

    int repeat_count = 0;
    for (int f = 0; f < 20; ++f) {
        input.BeginFrame();
        input.EndFrame(1.0 / 60.0);
        if (input.IsRepeated("up"_id)) ++repeat_count;
    }
    CHECK(repeat_count >= 1);
}
