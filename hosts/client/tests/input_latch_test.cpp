#include <engine/client/render/interpolation.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/late_input_latch.hpp>
#include <engine/sim/rewind.hpp>

#include "../app/options.hpp"
#include "../media.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>

TEST_CASE("hosts/client LateInputLatch forwards repeated_mask, look axes, and triggers into GameInput") {
    sim::SimRuntime runtime;
    auto& bridge = runtime.Bridge();
    sim::GameHost host(runtime);

    sim::LateInputLatch latch;
    latch.Publish(sim::HostInputUp | sim::HostInputAction, sim::HostInputConfirm, 0.5f, -0.75f,
                  sim::HostInputUp | sim::HostInputDown, 0.4f, -0.6f, 0.85f, 0.35f);
    // Second publish before sim tick OR-accumulates pressed and repeated edges.
    latch.Publish(sim::HostInputUp | sim::HostInputAction, sim::HostInputCancel, 0.5f, -0.75f, sim::HostInputLeft, 0.4f,
                  -0.6f, 0.85f, 0.35f);

    const sim::InputSnapshot latched = latch.Latch(true);
    CHECK(latched.held_mask == (sim::HostInputUp | sim::HostInputAction));
    CHECK(latched.pressed_mask == (sim::HostInputConfirm | sim::HostInputCancel));
    CHECK(latched.repeated_mask == (sim::HostInputUp | sim::HostInputDown | sim::HostInputLeft));
    CHECK(latched.move_x == doctest::Approx(0.5f));
    CHECK(latched.move_y == doctest::Approx(-0.75f));
    CHECK(latched.look_x == doctest::Approx(0.4f));
    CHECK(latched.look_y == doctest::Approx(-0.6f));
    CHECK(latched.trigger_l == doctest::Approx(0.85f));
    CHECK(latched.trigger_r == doctest::Approx(0.35f));

    // Verify end-to-end delivery into contract::GameInput via GameHost's C11 read_input service.
    bridge.input = latched;
    bridge.input.input_glyph_family = 2u; // Xbox
    contract::GameInput game_in{};
    const auto& svc = host.Services();
    REQUIRE(svc.read_input != nullptr);
    REQUIRE(svc.read_input(svc.host, &game_in));
    CHECK(game_in.held_mask == latched.held_mask);
    CHECK(game_in.pressed_mask == latched.pressed_mask);
    CHECK(game_in.repeated_mask == latched.repeated_mask);
    CHECK(game_in.move_x == doctest::Approx(0.5f));
    CHECK(game_in.move_y == doctest::Approx(-0.75f));
    CHECK(game_in.look_x == doctest::Approx(0.4f));
    CHECK(game_in.look_y == doctest::Approx(-0.6f));
    CHECK(game_in.trigger_l == doctest::Approx(0.85f));
    CHECK(game_in.trigger_r == doctest::Approx(0.35f));
    CHECK(game_in.input_glyph_family == 2u);

    // Second latch clears edge accumulators while preserving held/analog state.
    const sim::InputSnapshot next = latch.Latch(true);
    CHECK(next.pressed_mask == 0u);
    CHECK(next.repeated_mask == 0u);
    CHECK(next.held_mask == latched.held_mask);
    CHECK(next.look_x == doctest::Approx(0.4f));
    CHECK(next.trigger_l == doctest::Approx(0.85f));
}

TEST_CASE("hosts/client Media::Update drains audio_triggers once per frame without accumulating") {
    client::Media media;
    REQUIRE(media.Open(platform::os::DynLib{}, nullptr, nullptr, nullptr, true));

    sim::RenderFrameOutput frame{};
    auto push_sfx = [&frame](core::u64 id) {
        sim::AudioCommand cmd{};
        cmd.kind = sim::AudioCommand::Kind::PlaySound;
        cmd.id = id;
        cmd.gain = 0.85f;
        frame.audio_commands.push_back(cmd);
    };

    push_sfx(0u);
    push_sfx(1u);
    media.ApplyFrameAudio(frame);
    CHECK(frame.audio_commands.empty());
    CHECK(frame.audio_triggers.size() == 2u);

    media.Update(frame, 1.0 / 60.0);
    CHECK(frame.audio_triggers.empty());
    CHECK(media.LastTriggerCount() == 2u);

    // Next frame with no new commands must not replay prior triggers or retain them.
    media.Update(frame, 1.0 / 60.0);
    CHECK(frame.audio_triggers.empty());
    CHECK(media.LastTriggerCount() == 0u);
    CHECK(media.MovieState() == client::MoviePlaybackState::Idle);

    // Repeated single-trigger frames keep trigger queue drained to zero and count at 1.
    for (core::u64 i = 0u; i < 50u; ++i) {
        push_sfx(i % 4u);
        media.ApplyFrameAudio(frame);
        media.Update(frame, 1.0 / 60.0);
        CHECK(frame.audio_triggers.empty());
        CHECK(media.LastTriggerCount() == 1u);
    }
    media.Shutdown();
}

TEST_CASE("hosts/client Options parses --rewind-frames and --ui-document and RewindBuffer steps back world state") {
    char arg0[] = "host_desktop";
    char arg1[] = "--standalone";
    char arg2[] = "--game";
    char arg3[] = "dummy.so";
    char arg4[] = "--rewind-frames";
    char arg5[] = "60";
    char arg6[] = "--ui-document";
    char arg7[] = "hud.doc";
    char* argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, arg7};
    const client::Options opts = client::ParseOptions(8, argv);
    CHECK(opts.rewind_frames == 60u);
    CHECK(opts.ui_document == "hud.doc");

    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = opts.rewind_frames}};
    const std::array<core::byte, 4> snap1{core::byte{1}, core::byte{2}, core::byte{3}, core::byte{4}};
    const std::array<core::byte, 4> snap2{core::byte{9}, core::byte{8}, core::byte{7}, core::byte{6}};
    REQUIRE(rewind.PushBytes(1u, 1u, snap1));
    REQUIRE(rewind.PushBytes(2u, 1u, snap2));
    REQUIRE(rewind.Size() == 2u);

    core::u32 restored_schema = 0u;
    std::vector<core::byte> restored{};
    REQUIRE(rewind.StepBackBytes(restored_schema, restored));
    CHECK(rewind.Size() == 1u);
    CHECK(restored_schema == 1u);
    CHECK(restored.size() == 4u);
    CHECK(restored[0] == core::byte{1});
}

TEST_CASE("hosts/client Options parses gamer-first and developer CLI flags with CLI precedence") {
    char arg0[] = "host_desktop";
    char arg1[] = "--disc";
    char arg2[] = "/game/disc.cue";
    char arg3[] = "--game";
    char arg4[] = "game.so";
    char arg5[] = "--adapter";
    char arg6[] = "adapter.so";
    char arg7[] = "--save-dir";
    char arg8[] = "/saves/slot1";
    char arg9[] = "--renderer";
    char arg10[] = "vulkan";
    char arg11[] = "--widescreen";
    char arg12[] = "on";
    char arg13[] = "--preset";
    char arg14[] = "hd2d";
    char arg15[] = "--difficulty";
    char arg16[] = "challenge";
    char arg17[] = "--dragon-tier";
    char arg18[] = "12";
    char arg19[] = "--fps";
    char arg20[] = "144";
    char arg21[] = "--vsync";
    char arg22[] = "off";
    char arg23[] = "--scale";
    char arg24[] = "integer";
    char arg25[] = "--fullscreen";
    char arg26[] = "--mute";
    char arg27[] = "--trace-file";
    char arg28[] = "trace.json";
    char arg29[] = "--frametime-log";
    char arg30[] = "frames.csv";
    char arg31[] = "--gpu-debug";
    char arg32[] = "--update-dir";
    char arg33[] = "/updates";
    char* argv[] = {arg0,  arg1,  arg2,  arg3,  arg4,  arg5,  arg6,  arg7,  arg8,  arg9,  arg10, arg11,
                    arg12, arg13, arg14, arg15, arg16, arg17, arg18, arg19, arg20, arg21, arg22, arg23,
                    arg24, arg25, arg26, arg27, arg28, arg29, arg30, arg31, arg32, arg33};
    const client::Options opts = client::ParseOptions(34, argv);
    CHECK(opts.disc == "/game/disc.cue");
    CHECK(opts.profile == "/saves/slot1");
    CHECK(opts.renderer == "vulkan");
    CHECK(opts.display.aspect_mode == client::DisplayAspectMode::Wide16x9);
    CHECK(opts.display.scale_mode == client::DisplayScaleMode::Integer);
    CHECK(opts.preset == "hd2d");
    CHECK(opts.difficulty == "challenge");
    CHECK(opts.dragon_tier == 12);
    CHECK(opts.present_hz == 144u);
    CHECK(opts.fluid);
    CHECK(opts.vsync == "off");
    CHECK(opts.fullscreen);
    CHECK(opts.mute_audio);
    CHECK(opts.trace_file == "trace.json");
    CHECK(opts.frametime_log == "frames.csv");
    CHECK(opts.gpu_debug);
    CHECK(opts.update_dir == "/updates");

    // Enhanced gameplay CLI flags parse and validate cleanly.
    char f_pl[] = "--party-limit";
    char v_pl[] = "7";
    char f_er[] = "--encounter-rate";
    char v_er[] = "50";
    char f_xp[] = "--exp-mult";
    char v_xp[] = "200";
    char f_cu[] = "--currency-mult";
    char v_cu[] = "150";
    char f_ab[] = "--auto-battle";
    char f_na[] = "--no-autosave";
    char f_di[] = "--diorama";
    char f_rm[] = "--reduced-motion";
    char f_fr[] = "--flash-reduction";
    char f_pr[] = "--preset";
    char v_pr[] = "diorama";
    char* enh_argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, f_pl, v_pl, f_er, v_er,
                        f_xp, v_xp, f_cu, v_cu, f_ab, f_na, f_di, f_rm, f_fr, f_pr, v_pr};
    const client::Options enh_opts = client::ParseOptions(22, enh_argv);
    CHECK(enh_opts.party_limit == 7);
    CHECK(enh_opts.encounter_rate == 50);
    CHECK(enh_opts.exp_mult == 200);
    CHECK(enh_opts.currency_mult == 150);
    CHECK(enh_opts.auto_battle);
    CHECK(enh_opts.no_autosave);
    CHECK(enh_opts.diorama);
    CHECK(enh_opts.reduced_motion);
    CHECK(enh_opts.flash_reduction);
    CHECK(enh_opts.preset == "diorama");

    // Out-of-range --dragon-tier and invalid --vsync are rejected.
    char bad_tier[] = "21";
    char* bad_tier_argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, arg17, bad_tier};
    CHECK_THROWS_AS((void)client::ParseOptions(9, bad_tier_argv), std::invalid_argument);

    char bad_vsync[] = "fast";
    char* bad_vsync_argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, arg21, bad_vsync};
    CHECK_THROWS_AS((void)client::ParseOptions(9, bad_vsync_argv), std::invalid_argument);

#if !defined(_WIN32)
    // Quiet ENGINE_DISC fallback works when --disc is omitted, and CLI --disc always wins.
    const char* prev_env = std::getenv("ENGINE_DISC");
    const core::Str saved_env = prev_env != nullptr ? core::Str{prev_env} : core::Str{};
    const bool had_env = prev_env != nullptr;
    ::setenv("ENGINE_DISC", "/env/fallback.cue", 1);

    char* env_argv[] = {arg0, arg3, arg4, arg5, arg6};
    const client::Options env_opts = client::ParseOptions(5, env_argv);
    CHECK(env_opts.disc == "/env/fallback.cue");

    char* cli_wins_argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6};
    const client::Options cli_wins_opts = client::ParseOptions(7, cli_wins_argv);
    CHECK(cli_wins_opts.disc == "/game/disc.cue");

    if (had_env) {
        ::setenv("ENGINE_DISC", saved_env.c_str(), 1);
    } else {
        ::unsetenv("ENGINE_DISC");
    }
#endif
}

TEST_CASE("hosts/client Media::BindVideoProvider refuses host filesystem fallback on VFS miss") {
    const auto tmp = std::filesystem::temp_directory_path() / "engine_video_fallback_probe.webm";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << "not-a-virtual-path-payload";
    }
    struct Cleanup {
        std::filesystem::path p;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(p, ec);
        }
    } cleanup{tmp};

    core::JobSystem jobs(1);
    io::AsyncVFS empty_vfs(jobs);
    sim::SimRuntime runtime;
    client::Media media;
    media.BindVideoProvider(runtime.Bridge(), &empty_vfs);

    const core::Str host_path = tmp.string();
    REQUIRE(runtime.Bridge().video_provider.open != nullptr);
    const core::u64 handle = runtime.Bridge().video_provider.open(
        runtime.Bridge().video_provider.context, contract::StrView{host_path.data(), host_path.size()});
    CHECK(handle == 0u);
}

namespace {

std::vector<core::byte> MakePcm16MonoWav(core::u32 sample_rate, core::u32 num_samples, core::i16 amplitude) {
    const core::u32 data_bytes = num_samples * sizeof(core::i16);
    const core::u32 riff_size = 36u + data_bytes;
    std::vector<core::u8> out;
    out.reserve(44u + data_bytes);
    auto push_u16 = [&](core::u16 v) {
        out.push_back(static_cast<core::u8>(v & 0xFFu));
        out.push_back(static_cast<core::u8>((v >> 8u) & 0xFFu));
    };
    auto push_u32 = [&](core::u32 v) {
        out.push_back(static_cast<core::u8>(v & 0xFFu));
        out.push_back(static_cast<core::u8>((v >> 8u) & 0xFFu));
        out.push_back(static_cast<core::u8>((v >> 16u) & 0xFFu));
        out.push_back(static_cast<core::u8>((v >> 24u) & 0xFFu));
    };
    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    push_u32(riff_size);
    out.insert(out.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    push_u32(16u);
    push_u16(1u); // PCM
    push_u16(1u); // mono
    push_u32(sample_rate);
    push_u32(sample_rate * 2u);
    push_u16(2u);
    push_u16(16u);
    out.insert(out.end(), {'d', 'a', 't', 'a'});
    push_u32(data_bytes);
    for (core::u32 i = 0u; i < num_samples; ++i) {
        push_u16(static_cast<core::u16>(amplitude));
    }
    std::vector<core::byte> bytes(out.size());
    std::memcpy(bytes.data(), out.data(), out.size());
    return bytes;
}

} // namespace

TEST_CASE("hosts/client Media obeys mount-first audio precedence and streams WebM via ByteSource") {
    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);

    // Lower-priority mount has higher-preference extension (.opus); higher-priority mount has .wav.
    // Production lookup through both core::ResolveSemanticPath and Media::Open MUST pick high-priority WAV!
    auto base_mount = io::MakeMemoryMount({
        {"assets/audio/startup.opus", {core::byte{'O'}, core::byte{'P'}, core::byte{'U'}, core::byte{'S'}}},
    });
    auto high_mount = io::MakeMemoryMount({
        {"assets/audio/startup.wav", MakePcm16MonoWav(48000u, 256u, 12000)},
    });
    REQUIRE(base_mount.has_value());
    REQUIRE(high_mount.has_value());
    vfs.AddMount(*base_mount, 10, "pack.base");
    vfs.AddMount(*high_mount, 20, "pack.mod");

    const auto hit = core::ResolveSemanticPath(vfs.Snapshot(), core::SemanticNamespace::Audio, "startup");
    REQUIRE(hit.has_value());
    CHECK(hit->path == "assets/audio/startup.wav");
    CHECK(hit->extension == ".wav");

    client::Media media;
    REQUIRE(media.Open(platform::os::DynLib{}, nullptr, nullptr, nullptr, true, 48000u, &vfs, true));
    CHECK(media.LoadedClipCount() >= 1u);

#if defined(ENGINE_HAS_AV1)
    // Verify VideoStreams::CbOpen opens a valid WebM via streaming ByteSource without full-file buffering.
    class TrackingMovieMount final : public io::Mount {
    public:
        explicit TrackingMovieMount(std::vector<core::byte> webm_hdr, core::u64 total_size)
            : m_hdr(std::move(webm_hdr)), m_size(total_size) {}

        std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
            if (path == "assets/movies/intro.webm") return io::EntryInfo{m_size, false};
            return std::unexpected(io::VfsError::NotFound);
        }
        std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(std::string_view path) const override {
            if (path != "assets/movies/intro.webm") return std::unexpected(io::VfsError::NotFound);
            class Source final : public io::ByteSource {
            public:
                Source(const std::vector<core::byte>& hdr, core::u64 sz, core::u64& total_read)
                    : m_hdr(hdr), m_sz(sz), m_total_read(total_read) {}
                core::u64 size() const noexcept override { return m_sz; }
                std::expected<core::usize, io::ReadError> ReadAt(core::u64 off,
                                                                 std::span<std::byte> out) const override {
                    if (off > m_sz) return std::unexpected(io::ReadError::OutOfRange);
                    const core::usize n =
                        static_cast<core::usize>(std::min<core::u64>(static_cast<core::u64>(out.size()), m_sz - off));
                    m_total_read += static_cast<core::u64>(n);
                    std::memset(out.data(), 0, n);
                    if (off < m_hdr.size()) {
                        const core::usize cp = std::min(n, m_hdr.size() - static_cast<core::usize>(off));
                        std::memcpy(out.data(), m_hdr.data() + static_cast<core::usize>(off), cp);
                    }
                    return n;
                }

            private:
                const std::vector<core::byte>& m_hdr;
                core::u64 m_sz;
                core::u64& m_total_read;
            };
            return std::make_unique<Source>(m_hdr, m_size, total_bytes_read);
        }
        std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override {
            return std::vector<io::DirEntry>{};
        }
        mutable core::u64 total_bytes_read = 0u;

    private:
        std::vector<core::byte> m_hdr;
        core::u64 m_size;
    };

    static constexpr core::u8 kWebmPrefix[] = {
        0x1A, 0x45, 0xDF, 0xA3, 0x85, 0x42, 0x82, 0x82, 'w',  'm',  0x18, 0x53, 0x80, 0x67, 0xFF, 0x16,
        0x54, 0xAE, 0x6B, 0x96, 0xAE, 0x94, 0xD7, 0x81, 0x01, 0x86, 0x85, 'V',  '_',  'A',  'V',  '1',
        0xE0, 0x88, 0xB0, 0x82, 0x01, 0x40, 0xBA, 0x82, 0x00, 0xF0, 0x1F, 0x43, 0xB6, 0x75, 0x80,
    };
    std::vector<core::byte> hdr_bytes(sizeof(kWebmPrefix));
    std::memcpy(hdr_bytes.data(), kWebmPrefix, sizeof(kWebmPrefix));
    constexpr core::u64 kMovieSize = core::u64{80} * core::kBytesPerMiB;
    auto movie_mount = std::make_shared<TrackingMovieMount>(std::move(hdr_bytes), kMovieSize);
    vfs.AddMount(movie_mount, 30, "pack.movies");

    sim::SimRuntime runtime;
    media.BindVideoProvider(runtime.Bridge(), &vfs);
    constexpr core::StrView kMovieId = "intro";
    const core::u64 h = runtime.Bridge().video_provider.open(runtime.Bridge().video_provider.context,
                                                             contract::StrView{kMovieId.data(), kMovieId.size()});
    REQUIRE(h != 0u);
    CHECK(movie_mount->total_bytes_read <= core::usize{64} * 1024u);
    runtime.Bridge().video_provider.close(runtime.Bridge().video_provider.context, h);
#endif
    media.Shutdown();
}
