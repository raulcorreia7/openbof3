#include <algorithm>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <platform/platform.hpp>
#include <vector>

using namespace core;

namespace {

constexpr u32 kTestBlockFrames = 256u;
constexpr u32 kTestSampleRate = 48000u;
constexpr u32 kTestChannels = 2u;
constexpr f32 kSignalAmplitude = 0.5f;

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

    std::error_code ec;
    const auto nested_dir = tmp.dir / "a" / "b" / "c";
    std::filesystem::create_directories(nested_dir, ec);
    const auto nested_file = nested_dir / "nested.luau";
    WriteTextFile(nested_file, "return 3\n");
    events = watcher.PollChanges();
    CHECK(has_path(events, "a/b/c/nested.luau", false));

    std::filesystem::remove(script_path, ec);
    events = watcher.PollChanges();
    CHECK(has_path(events, "control.luau", true));

    watcher.Stop();

    auto opened = platform::OpenDirectoryWatcher(tmp.dir.string(), 0u);
    REQUIRE(opened != nullptr);
    CHECK(platform::OpenDirectoryWatcher((tmp.dir / "does_not_exist").string(), 0u) == nullptr);
}

TEST_CASE("platform::AudioOutputDevice pulls frames through callback") {
    struct ConstGen {
        f32 amp = kSignalAmplitude;
    } gen;

    auto cb = [](void* ud, f32* out, u32 frames, u32 channels) noexcept {
        const auto* g = static_cast<const ConstGen*>(ud);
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

    platform::AudioOutputDevice dev;
    (void)dev.Open(cfg, cb, &gen);

    std::vector<f32> buf(static_cast<usize>(kTestBlockFrames) * kTestChannels, 0.0f);
    dev.PullFrames(buf.data(), kTestBlockFrames);
    CHECK(buf.back() == doctest::Approx(kSignalAmplitude));
    CHECK(dev.FramesDelivered() == kTestBlockFrames);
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
