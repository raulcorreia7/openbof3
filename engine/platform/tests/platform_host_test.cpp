#include <algorithm>
#include <cstring>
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
        dir = std::filesystem::temp_directory_path() / ("engine_platform_test_" + Str{suffix});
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

TEST_CASE("platform::FileWatcher Win32 notify parser bounds checks and overflow rescan") {
    auto append_record = [](std::vector<u8>& buf, u32 next_offset, u32 action, u32 name_bytes,
                            std::u16string_view name) {
        const usize start = buf.size();
        const usize raw_len = 12u + name.size() * sizeof(char16_t);
        const usize total = next_offset > raw_len ? next_offset : raw_len;
        buf.resize(start + total, 0u);
        std::memcpy(buf.data() + start, &next_offset, sizeof(u32));
        std::memcpy(buf.data() + start + 4u, &action, sizeof(u32));
        std::memcpy(buf.data() + start + 8u, &name_bytes, sizeof(u32));
        if (!name.empty()) {
            std::memcpy(buf.data() + start + 12u, name.data(), name.size() * sizeof(char16_t));
        }
    };

    // Valid two-record batch normalizes backslashes and classifies actions.
    std::vector<u8> valid_buf;
    const std::u16string n1 = u"sub\\a.luau";
    const std::u16string n2 = u"b.png";
    const u32 n1_bytes = static_cast<u32>(n1.size() * sizeof(char16_t));
    const u32 n2_bytes = static_cast<u32>(n2.size() * sizeof(char16_t));
    const u32 rec1_stride = (12u + n1_bytes + 3u) & ~3u;
    append_record(valid_buf, rec1_stride, 3u, n1_bytes, n1);
    append_record(valid_buf, 0u, 2u, n2_bytes, n2);

    std::vector<io::FileChangeEvent> events;
    REQUIRE(platform::internal::ParseWin32NotifyBuffer(valid_buf, 100u, events));
    REQUIRE(events.size() == 2u);
    CHECK(events[0].path == "sub/a.luau");
    CHECK_FALSE(events[0].removed);
    CHECK(events[0].kind == io::WatchAssetKind::Script);
    CHECK(events[1].path == "b.png");
    CHECK(events[1].removed);
    CHECK(events[1].kind == io::WatchAssetKind::Texture);

    // Truncated header (< 12 bytes) is rejected.
    std::vector<u8> short_hdr(8u, 0u);
    events.clear();
    CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(short_hdr, 100u, events));

    // FileNameLength exceeding remaining buffer bytes is rejected without OOB read.
    std::vector<u8> oob_name;
    append_record(oob_name, 0u, 3u, 64u, u"ok");
    events.clear();
    CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(oob_name, 100u, events));

    // Odd FileNameLength (misaligned UTF-16 byte count) is rejected.
    std::vector<u8> odd_name;
    append_record(odd_name, 0u, 3u, 3u, u"ab");
    events.clear();
    CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(odd_name, 100u, events));

    // NextEntryOffset smaller than record length or past buffer end is rejected.
    std::vector<u8> bad_step;
    append_record(bad_step, 4u, 3u, 4u, u"ab");
    events.clear();
    CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(bad_step, 100u, events));

    std::vector<u8> oob_step;
    append_record(oob_step, 999u, 3u, 4u, u"ab");
    oob_step.resize(16u);
    events.clear();
    CHECK_FALSE(platform::internal::ParseWin32NotifyBuffer(oob_step, 100u, events));

    // Overflow rescan (ERROR_NOTIFY_ENUM_DIR recovery) emits current files and removed vanished files.
    TempDirGuard tmp("rescan");
    WriteTextFile(tmp.dir / "kept.luau", "return 1\n");
    WriteTextFile(tmp.dir / "added.luau", "return 2\n");
    std::vector<Str> known{"gone.luau", "kept.luau"};
    events.clear();
    platform::internal::RescanWatchedRoot(tmp.dir.string(), 200u, known, events);
    const auto has = [&](StrView path, bool removed) {
        return std::ranges::any_of(
            events, [&](const io::FileChangeEvent& ev) { return ev.path == path && ev.removed == removed; });
    };
    CHECK(has("kept.luau", false));
    CHECK(has("added.luau", false));
    CHECK(has("gone.luau", true));
    CHECK(known == std::vector<Str>{"added.luau", "kept.luau"});
}
