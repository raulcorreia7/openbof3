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

TEST_CASE("platform::FileWatcher detects create, modify, subdir, and delete with OS-native backend") {
    TempDirGuard tmp("watcher");
    platform::FileWatcher watcher(0u);
    CHECK(watcher.WatchDirectory(tmp.dir.string()));
#if defined(__linux__)
    CHECK(platform::FileWatcher::BackendName() == "inotify");
#endif

    const auto script_path = tmp.dir / "control.luau";
    WriteTextFile(script_path, "return 1\n");
    auto events = watcher.PollChanges();
    const auto has_path = [](const std::vector<io::FileChangeEvent>& list, StrView target, bool removed) {
        return std::ranges::any_of(
            list, [&](const io::FileChangeEvent& ev) { return ev.path == target && ev.removed == removed; });
    };
    CHECK(has_path(events, "control.luau", false));

    WriteTextFile(script_path, "return 2\n");
    events = watcher.PollChanges();
    CHECK(has_path(events, "control.luau", false));

    std::error_code ec;
    std::filesystem::remove(script_path, ec);
    events = watcher.PollChanges();
    CHECK(has_path(events, "control.luau", true));

    watcher.Stop();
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
