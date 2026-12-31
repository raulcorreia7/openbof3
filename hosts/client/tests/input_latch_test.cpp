#include <engine/client/editor/platform.hpp>
#include <engine/client/render/frame_pacer.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/late_input_latch.hpp>
#include <engine/sim/rewind.hpp>

#include "../app/client.hpp"
#include "../app/dev_script_runner.hpp"
#include "../app/options.hpp"
#include "../media.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

client::Options ParseArgs(std::initializer_list<const char*> args) {
    std::vector<std::string> storage(args.begin(), args.end());
    std::vector<char*> argv;
    argv.reserve(storage.size());
    for (auto& s : storage) argv.push_back(s.data());
    return client::ParseOptions(static_cast<int>(argv.size()), argv.data());
}

std::vector<core::byte> MakePcm16MonoWav(core::u32 rate, core::u32 samples, core::i16 amp) {
    const core::u32 data_bytes = samples * sizeof(core::i16);
    std::vector<core::byte> out;
    out.reserve(44u + data_bytes);
    auto put_str = [&](std::string_view s) {
        for (char c : s) out.push_back(static_cast<core::byte>(c));
    };
    put_str("RIFF");
    fixtures::AppendLe32(out, 36u + data_bytes);
    put_str("WAVEfmt ");
    fixtures::AppendLe32(out, 16u);
    fixtures::AppendLe16(out, 1u);
    fixtures::AppendLe16(out, 1u);
    fixtures::AppendLe32(out, rate);
    fixtures::AppendLe32(out, rate * 2u);
    fixtures::AppendLe16(out, 2u);
    fixtures::AppendLe16(out, 16u);
    put_str("data");
    fixtures::AppendLe32(out, data_bytes);
    for (core::u32 i = 0u; i < samples; ++i) fixtures::AppendLe16(out, static_cast<core::u16>(amp));
    return out;
}

} // namespace

TEST_CASE("hosts/client LateInputLatch forwards repeated_mask, look axes, and triggers into GameInput") {
    sim::SimRuntime runtime;
    sim::GameHost host(runtime);
    sim::LateInputLatch latch;
    latch.Publish(sim::HostInputUp | sim::HostInputAction, sim::HostInputConfirm, 0.5f, -0.75f,
                  sim::HostInputUp | sim::HostInputDown, 0.4f, -0.6f, 0.85f, 0.35f);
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

    runtime.Bridge().input = latched;
    runtime.Bridge().input.input_glyph_family = 2u;
    contract::GameInput gi{};
    REQUIRE((host.Services().read_input != nullptr && host.Services().read_input(host.Services().host, &gi)));
    CHECK((gi.held_mask == latched.held_mask && gi.pressed_mask == latched.pressed_mask &&
           gi.repeated_mask == latched.repeated_mask && gi.input_glyph_family == 2u));
    CHECK((gi.move_x == doctest::Approx(0.5f) && gi.move_y == doctest::Approx(-0.75f) &&
           gi.look_x == doctest::Approx(0.4f) && gi.look_y == doctest::Approx(-0.6f) &&
           gi.trigger_l == doctest::Approx(0.85f) && gi.trigger_r == doctest::Approx(0.35f)));

    const sim::InputSnapshot next = latch.Latch(true);
    CHECK((next.pressed_mask == 0u && next.repeated_mask == 0u && next.held_mask == latched.held_mask));
    CHECK((next.look_x == doctest::Approx(0.4f) && next.trigger_l == doctest::Approx(0.85f)));
}

TEST_CASE("hosts/client Media::Update drains audio_triggers once per frame without accumulating") {
    client::Media media;
    REQUIRE(media.Open(platform::os::DynLib{}, nullptr, nullptr, nullptr, true));

    sim::RenderFrameOutput frame{};
    auto push_sfx = [&](core::u64 id) {
        frame.audio_commands.push_back(
            sim::AudioCommand{.kind = sim::AudioCommand::Kind::PlaySound, .id = id, .gain = 0.85f});
    };
    push_sfx(0u);
    push_sfx(1u);
    media.ApplyFrameAudio(frame);
    CHECK((frame.audio_commands.empty() && frame.audio_triggers.size() == 2u));

    media.Update(frame, 1.0 / 60.0);
    CHECK((frame.audio_triggers.empty() && media.LastTriggerCount() == 2u));

    media.Update(frame, 1.0 / 60.0);
    CHECK((frame.audio_triggers.empty() && media.LastTriggerCount() == 0u &&
           media.MovieState() == client::MoviePlaybackState::Idle));

    for (core::u64 i = 0u; i < 50u; ++i) {
        push_sfx(i % 4u);
        media.ApplyFrameAudio(frame);
        media.Update(frame, 1.0 / 60.0);
        CHECK((frame.audio_triggers.empty() && media.LastTriggerCount() == 1u));
    }
    media.Shutdown();
}

TEST_CASE("hosts/client Options parses CLI flags, precedence, and RewindBuffer step-back") {
    const auto rw_opts = ParseArgs(
        {"host_desktop", "--standalone", "--game", "dummy.so", "--rewind-frames", "60", "--ui-document", "hud.doc"});
    CHECK((rw_opts.rewind_frames == 60u && rw_opts.ui_document == "hud.doc"));

    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = rw_opts.rewind_frames}};
    const std::array<core::byte, 4> s1{core::byte{1}, core::byte{2}, core::byte{3}, core::byte{4}};
    const std::array<core::byte, 4> s2{core::byte{9}, core::byte{8}, core::byte{7}, core::byte{6}};
    REQUIRE((rewind.PushBytes(1u, 1u, s1) && rewind.PushBytes(2u, 1u, s2) && rewind.Size() == 2u));
    core::u32 schema = 0u;
    std::vector<core::byte> restored;
    REQUIRE(rewind.StepBackBytes(schema, restored));
    CHECK((rewind.Size() == 1u && schema == 1u && restored.size() == 4u && restored[0] == core::byte{1}));

    const auto opts = ParseArgs({"host_desktop", "--disc",       "/game/disc.cue",
                                 "--game",       "game.so",      "--adapter",
                                 "adapter.so",   "--save-dir",   "/saves/slot1",
                                 "--renderer",   "vulkan",       "--widescreen",
                                 "on",           "--preset",     "hd2d",
                                 "--difficulty", "challenge",    "--dragon-tier",
                                 "12",           "--fps",        "144",
                                 "--vsync",      "off",          "--scale",
                                 "integer",      "--fullscreen", "--mute",
                                 "--trace-file", "trace.json",   "--frametime-log",
                                 "frames.csv",   "--gpu-debug",  "--update-dir",
                                 "/updates"});
    CHECK((opts.disc == "/game/disc.cue" && opts.profile == "/saves/slot1" && opts.renderer == "vulkan" &&
           opts.display.aspect_mode == client::DisplayAspectMode::Wide16x9 &&
           opts.display.scale_mode == client::DisplayScaleMode::Integer && opts.preset == "hd2d" &&
           opts.difficulty == "challenge" && opts.dragon_tier == 12 && opts.present_hz == 144u && opts.fluid &&
           opts.vsync == "off" && opts.fullscreen && opts.mute_audio && opts.trace_file == "trace.json" &&
           opts.frametime_log == "frames.csv" && opts.gpu_debug && opts.update_dir == "/updates"));

    const auto enh = ParseArgs({"host_desktop",
                                "--disc",
                                "/game/disc.cue",
                                "--game",
                                "game.so",
                                "--adapter",
                                "adapter.so",
                                "--party-limit",
                                "7",
                                "--encounter-rate",
                                "50",
                                "--exp-mult",
                                "200",
                                "--currency-mult",
                                "150",
                                "--auto-battle",
                                "--no-autosave",
                                "--diorama",
                                "--reduced-motion",
                                "--flash-reduction",
                                "--preset",
                                "diorama"});
    CHECK((enh.party_limit == 7 && enh.encounter_rate == 50 && enh.exp_mult == 200 && enh.currency_mult == 150 &&
           enh.auto_battle && enh.no_autosave && enh.diorama && enh.reduced_motion && enh.flash_reduction &&
           enh.preset == "diorama"));

    CHECK_THROWS_AS((void)ParseArgs({"host_desktop", "--disc", "/game/disc.cue", "--game", "game.so", "--adapter",
                                     "adapter.so", "--dragon-tier", "21"}),
                    std::invalid_argument);
    CHECK_THROWS_AS((void)ParseArgs({"host_desktop", "--disc", "/game/disc.cue", "--game", "game.so", "--adapter",
                                     "adapter.so", "--vsync", "fast"}),
                    std::invalid_argument);

#if !defined(_WIN32)
    const auto prev_env = fixtures::GetEnvOpt("ENGINE_DISC");
    ::setenv("ENGINE_DISC", "/env/fallback.cue", 1);
    CHECK(ParseArgs({"host_desktop", "--game", "game.so", "--adapter", "adapter.so"}).disc == "/env/fallback.cue");
    CHECK(
        ParseArgs({"host_desktop", "--disc", "/game/disc.cue", "--game", "game.so", "--adapter", "adapter.so"}).disc ==
        "/game/disc.cue");
    if (prev_env)
        ::setenv("ENGINE_DISC", prev_env->c_str(), 1);
    else
        ::unsetenv("ENGINE_DISC");
#endif
}

TEST_CASE("hosts/client Media::BindVideoProvider refuses host filesystem fallback on VFS miss") {
    fixtures::TemporaryDirectory tmp;
    const auto probe = tmp.Path() / "video_fallback_probe.webm";
    fixtures::WriteTextFile(probe, "not-a-virtual-path-payload");

    core::JobSystem jobs(1);
    io::AsyncVFS empty_vfs(jobs);
    sim::SimRuntime runtime;
    client::Media media;
    media.BindVideoProvider(runtime.Bridge(), &empty_vfs);

    const core::Str host_path = probe.string();
    REQUIRE(runtime.Bridge().video_provider.open != nullptr);
    CHECK(runtime.Bridge().video_provider.open(runtime.Bridge().video_provider.context,
                                               contract::StrView{host_path.data(), host_path.size()}) == 0u);
}

TEST_CASE("hosts/client Media obeys mount-first audio precedence and streams WebM via ByteSource") {
    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    auto base = io::MakeMemoryMount({{"assets/audio/startup.opus", fixtures::ToBytes("OPUS")}});
    auto high = io::MakeMemoryMount({{"assets/audio/startup.wav", MakePcm16MonoWav(48000u, 256u, 12000)}});
    REQUIRE((base.has_value() && high.has_value()));
    vfs.AddMount(*base, 10, "pack.base");
    vfs.AddMount(*high, 20, "pack.mod");

    const auto hit = core::ResolveSemanticPath(vfs.Snapshot(), core::SemanticNamespace::Audio, "startup");
    REQUIRE((hit.has_value() && hit->path == "assets/audio/startup.wav" && hit->extension == ".wav"));

    client::Media media;
    REQUIRE(media.Open(platform::os::DynLib{}, nullptr, nullptr, nullptr, true, 48000u, &vfs, true));
    CHECK(media.LoadedClipCount() >= 1u);

#if defined(ENGINE_HAS_AV1)
    class TrackingMovieMount final : public io::Mount {
    public:
        TrackingMovieMount(std::vector<core::byte> hdr, core::u64 sz) : m_hdr(std::move(hdr)), m_size(sz) {}
        std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view p) const override {
            if (p == "assets/movies/intro.webm") return io::EntryInfo{m_size, false};
            return std::unexpected(io::VfsError::NotFound);
        }
        std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(std::string_view p) const override {
            if (p != "assets/movies/intro.webm") return std::unexpected(io::VfsError::NotFound);
            class Source final : public io::ByteSource {
            public:
                Source(const std::vector<core::byte>& h, core::u64 sz, core::u64& rd) : m_h(h), m_sz(sz), m_rd(rd) {}
                core::u64 size() const noexcept override { return m_sz; }
                std::expected<core::usize, io::ReadError> ReadAt(core::u64 off,
                                                                 std::span<std::byte> out) const override {
                    if (off > m_sz) return std::unexpected(io::ReadError::OutOfRange);
                    const auto n = static_cast<core::usize>(std::min<core::u64>(out.size(), m_sz - off));
                    m_rd += n;
                    std::memset(out.data(), 0, n);
                    if (off < m_h.size())
                        std::memcpy(out.data(), m_h.data() + static_cast<core::usize>(off),
                                    std::min(n, m_h.size() - static_cast<core::usize>(off)));
                    return n;
                }

            private:
                const std::vector<core::byte>& m_h;
                core::u64 m_sz;
                core::u64& m_rd;
            };
            return std::make_unique<Source>(m_hdr, m_size, total_bytes_read);
        }
        std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override { return {}; }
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
    std::vector<core::byte> hdr(sizeof(kWebmPrefix));
    std::memcpy(hdr.data(), kWebmPrefix, sizeof(kWebmPrefix));
    auto movie_mount = std::make_shared<TrackingMovieMount>(std::move(hdr), core::u64{80} * core::kBytesPerMiB);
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

TEST_CASE("hosts/client ResolveLaunchPolicy enforces strict --vanilla policy and flag-order independence") {
    // 1. Normal non-vanilla launch allows all capabilities.
    {
        sim::GameplayCliOptions opts{};
        opts.precision = "modern";
        opts.difficulty = "challenge";
        opts.dragon_tier = 5;
        opts.diorama = true;
        opts.auto_battle = true;
        sim::EffectiveLaunchPolicy policy{};
        core::Str err{};
        REQUIRE(sim::ResolveLaunchPolicy(opts, true, true, 60u, policy, err));
        CHECK(err.empty());
        CHECK_FALSE(policy.vanilla);
        CHECK((policy.allow_mods && policy.allow_loose_overrides && policy.allow_scripts && policy.allow_live_reload &&
               policy.allow_editor && policy.allow_dev_mode && policy.allow_rewind && policy.allow_fast_forward &&
               policy.allow_diorama && policy.allow_non_vanilla_overrides));
    }

    // 2. Clean --vanilla launch (including neutral defaults) disables every allow_* capability.
    {
        sim::GameplayCliOptions opts{};
        opts.vanilla = true;
        opts.precision = "retail";
        opts.difficulty = "classic";
        opts.dragon_tier = 0;
        opts.encounter_rate = 100;
        opts.exp_mult = 100;
        opts.currency_mult = 100;
        sim::EffectiveLaunchPolicy policy{};
        core::Str err{};
        REQUIRE(sim::ResolveLaunchPolicy(opts, false, false, 0u, policy, err));
        CHECK(err.empty());
        CHECK(policy.vanilla);
        CHECK_FALSE(policy.allow_mods);
        CHECK_FALSE(policy.allow_loose_overrides);
        CHECK_FALSE(policy.allow_scripts);
        CHECK_FALSE(policy.allow_live_reload);
        CHECK_FALSE(policy.allow_editor);
        CHECK_FALSE(policy.allow_dev_mode);
        CHECK_FALSE(policy.allow_rewind);
        CHECK_FALSE(policy.allow_fast_forward);
        CHECK_FALSE(policy.allow_diorama);
        CHECK_FALSE(policy.allow_non_vanilla_overrides);

        opts.difficulty = "off";
        CHECK(sim::ResolveLaunchPolicy(opts, false, false, 0u, policy, err));
    }

    // 3. Direct ResolveLaunchPolicy rejects every conflicting flag under --vanilla.
    {
        auto check_conflict = [](const sim::GameplayCliOptions& opts, bool dev_mode, bool editor_mode,
                                 core::u32 rewind_frames) {
            sim::EffectiveLaunchPolicy policy{};
            core::Str err{};
            CHECK_FALSE(sim::ResolveLaunchPolicy(opts, dev_mode, editor_mode, rewind_frames, policy, err));
            CHECK_FALSE(err.empty());
        };
        sim::GameplayCliOptions base{};
        base.vanilla = true;
        check_conflict(base, true, false, 0u);
        check_conflict(base, false, true, 0u);
        check_conflict(base, false, false, 30u);

        {
            auto o = base;
            o.precision = "modern";
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.diorama = true;
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.auto_battle = true;
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.dragon_tier = 1;
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.difficulty = "balanced";
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.party_limit = 4;
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.encounter_rate = 50;
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.exp_mult = 200;
            check_conflict(o, false, false, 0u);
        }
        {
            auto o = base;
            o.currency_mult = 150;
            check_conflict(o, false, false, 0u);
        }
    }

    // 4. ParseOptions rejects conflicting flags in BOTH orders under --vanilla.
    {
        const auto clean =
            ParseArgs({"host_desktop", "--standalone", "--game", "dummy.so", "--vanilla", "--difficulty", "classic"});
        CHECK(clean.launch_policy.vanilla);
        CHECK_FALSE(clean.launch_policy.allow_mods);
        CHECK_FALSE(clean.launch_policy.allow_loose_overrides);
        CHECK_FALSE(clean.launch_policy.allow_scripts);
        CHECK_FALSE(clean.launch_policy.allow_live_reload);
        CHECK_FALSE(clean.launch_policy.allow_rewind);

        const std::vector<std::vector<const char*>> conflicts = {
            {"--dev-mode"},
            {"--editor"},
            {"--precision", "modern"},
            {"--diorama"},
            {"--rewind-frames", "30"},
            {"--auto-battle"},
            {"--dragon-tier", "2"},
            {"--difficulty", "challenge"},
            {"--party-limit", "4"},
            {"--encounter-rate", "50"},
            {"--exp-mult", "200"},
            {"--currency-mult", "150"},
        };
        for (const auto& flag_args : conflicts) {
            std::vector<std::string> vanilla_first = {"host_desktop", "--standalone", "--game", "dummy.so",
                                                      "--vanilla"};
            for (const char* a : flag_args) vanilla_first.emplace_back(a);
            std::vector<char*> argv1;
            argv1.reserve(vanilla_first.size());
            for (auto& s : vanilla_first) argv1.push_back(s.data());
            CHECK_THROWS_AS((void)client::ParseOptions(static_cast<int>(argv1.size()), argv1.data()),
                            std::invalid_argument);

            std::vector<std::string> vanilla_last = {"host_desktop", "--standalone", "--game", "dummy.so"};
            for (const char* a : flag_args) vanilla_last.emplace_back(a);
            vanilla_last.emplace_back("--vanilla");
            std::vector<char*> argv2;
            argv2.reserve(vanilla_last.size());
            for (auto& s : vanilla_last) argv2.push_back(s.data());
            CHECK_THROWS_AS((void)client::ParseOptions(static_cast<int>(argv2.size()), argv2.data()),
                            std::invalid_argument);
        }
    }
}

TEST_CASE("hosts/client InputActionMap profiles, gamepad rebind TOML round-trip, chords, opposing axes, and recovery") {
    using client::CancelOpposingDirections;
    using client::ChordCapturePhase;
    using client::ChordCaptureState;
    using client::InputActionMap;
    using client::InputProfile;
    using client::RecoveryHoldTracker;

    // 1. Default vs Enhanced profiles.
    InputActionMap def_map;
    def_map.ResetDefaults(InputProfile::Default);
    CHECK((def_map.ActionMaskForKey(43u) & client::InputKeyMenu) != 0u);
    CHECK((def_map.ActionMaskForKey(66u) & client::InputKeyLoad) != 0u);
    CHECK((def_map.ActionMaskForKey(21u) & client::InputKeyRewind) != 0u);

    InputActionMap enh_map;
    enh_map.ResetDefaults(InputProfile::Enhanced);
    CHECK((enh_map.ActionMaskForKey(41u) & client::InputKeyMenu) != 0u);
    CHECK((enh_map.ActionMaskForKey(58u) & client::InputKeyShare) != 0u);
    CHECK((enh_map.ActionMaskForKey(10u) & client::InputKeySelect) != 0u);
    CHECK((enh_map.ActionMaskForKey(43u) & client::InputKeyFastForward) != 0u);
    CHECK((enh_map.ActionMaskForKey(61u) & client::InputKeyRewind) != 0u);
    CHECK((enh_map.ActionMaskForKey(62u) & client::InputKeySave) != 0u);
    CHECK((enh_map.ActionMaskForKey(63u) & client::InputKeyMods) != 0u);
    CHECK((enh_map.ActionMaskForKey(64u) & client::InputKeyLoad) != 0u);
    CHECK((enh_map.ActionMaskForKey(65u) & client::InputKeyDevOverlay) != 0u);
    CHECK((enh_map.ActionMaskForKey(66u) & client::InputKeyDevConsole) != 0u);
    CHECK((enh_map.ActionMaskForKey(68u) & client::InputKeyReload) != 0u);
    CHECK((enh_map.ActionMaskForKey(69u) & client::InputKeyScreenshot) != 0u);
    CHECK((enh_map.ActionMaskForKey(19u) & client::InputKeyPause) != 0u);
    CHECK(enh_map.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::South)) ==
          client::InputKeyConfirm);
    CHECK(enh_map.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::East)) ==
          client::InputKeyCancel);

    // 2. Gamepad rebinding + TOML round-trip + backward compatibility with keyboard-only TOML.
    enh_map.RebindGamepadButton(client::InputKeyConfirm, static_cast<core::u32>(platform::GamepadButton::East));
    enh_map.AddGamepadBinding(static_cast<core::u32>(platform::GamepadButton::South), client::InputKeyCancel);
    CHECK(enh_map.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::East)) ==
          client::InputKeyConfirm);
    CHECK(enh_map.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::South)) ==
          client::InputKeyCancel);

    const core::Str serialized = enh_map.SerializeToml();
    CHECK(serialized.find("[gamepad]") != core::Str::npos);

    InputActionMap restored;
    REQUIRE(restored.LoadToml(serialized));
    CHECK(restored.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::East)) ==
          client::InputKeyConfirm);
    CHECK(restored.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::South)) ==
          client::InputKeyCancel);

    constexpr core::StrView kKeyboardOnlyToml = "[keyboard]\nconfirm = [\"Key#40\"]\n";
    REQUIRE(restored.LoadToml(kKeyboardOnlyToml));
    CHECK(restored.ActionMaskForKey(40u) == client::InputKeyConfirm);
    CHECK(restored.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::East)) ==
          client::InputKeyConfirm);

    // 3. ChordCaptureState: neutral wait -> largest simultaneous chord -> commit on first release -> Escape cancel.
    ChordCaptureState capture;
    capture.Begin();
    const std::array<core::u32, 1u> enter_key{40u};
    const std::array<core::u32, 1u> mod_key{224u};
    const std::array<core::u32, 2u> chord_keys{224u, 22u};
    const std::array<core::u32, 2u> esc_keys{224u, ChordCaptureState::kEscapeScancode};
    const std::array<core::u32, 1u> pad_south{static_cast<core::u32>(platform::GamepadButton::South)};

    CHECK(capture.Update(enter_key, {}) == ChordCapturePhase::WaitingForNeutral);
    CHECK(capture.Update({}, {}) == ChordCapturePhase::Capturing);
    CHECK(capture.Update(mod_key, {}) == ChordCapturePhase::Capturing);
    CHECK(capture.Update(chord_keys, pad_south) == ChordCapturePhase::Capturing);
    CHECK(capture.Update(mod_key, pad_south) == ChordCapturePhase::Committed);
    REQUIRE(capture.IsCommitted());
    CHECK(capture.Captured().keys == std::vector<core::u32>{22u, 224u});
    CHECK(capture.Captured().gamepad_buttons == std::vector<core::u32>{0u});

    capture.Begin();
    CHECK(capture.Update({}, {}) == ChordCapturePhase::Capturing);
    CHECK(capture.Update(mod_key, {}) == ChordCapturePhase::Capturing);
    CHECK(capture.Update(esc_keys, {}) == ChordCapturePhase::Cancelled);
    CHECK((capture.IsCancelled() && capture.Captured().Empty()));

    // 4. CancelOpposingDirections.
    CHECK(CancelOpposingDirections(client::InputKeyLeft | client::InputKeyRight) == client::InputKeyNone);
    CHECK(CancelOpposingDirections(client::InputKeyUp | client::InputKeyDown) == client::InputKeyNone);
    CHECK(CancelOpposingDirections(client::InputKeyLeft | client::InputKeyRight | client::InputKeyUp |
                                   client::InputKeyConfirm) == (client::InputKeyUp | client::InputKeyConfirm));
    CHECK(CancelOpposingDirections(client::InputKeyLeft | client::InputKeyDown) ==
          (client::InputKeyLeft | client::InputKeyDown));

    // 5. RecoveryHoldTracker: 0.999s false, 1.000s true strictly once, release resets immediately.
    RecoveryHoldTracker recovery;
    CHECK_FALSE(recovery.Step(true, true, 0.999));
    CHECK(recovery.Step(true, true, 0.001));
    CHECK_FALSE(recovery.Step(true, true, 0.250));
    CHECK_FALSE(recovery.Step(true, false, 0.016));
    CHECK(recovery.AccumulatedSec() == doctest::Approx(0.0));
    CHECK_FALSE(recovery.Step(true, true, 0.500));
    CHECK(recovery.Step(true, true, 0.500));
}

TEST_CASE("hosts/client FramePacer 120 Hz VRR clock probe preserves catch-up VBlanks and bounded phase drift") {
    constexpr core::f64 kSimTickSec = 1.0 / 60.0;
    constexpr core::f64 kNominalHz = 120.0;
    constexpr core::f64 kVrrMidHz = 107.5;
    constexpr core::f64 kVrrAmpHz = 12.5;
    constexpr core::f64 kPhaseStepRad = 0.07;
    constexpr core::u32 kProbeFrames = 2000u;
    constexpr core::f64 kMaxPhaseDriftSec = 1.0e-6;

    client::FramePacer pacer;
    pacer.Configure(kSimTickSec, client::FramePacer::kDefaultMaxCatchupTicks);
    pacer.Reset(0.0, kNominalHz);

    client::DisplayCadence auto_vrr_cadence;
    auto_vrr_cadence.Reset(kNominalHz);

    core::f64 now_sec = 0.0;
    core::u64 total_sim_ticks = 0u;
    for (core::u32 frame = 0u; frame < kProbeFrames; ++frame) {
        const core::f64 hz = kVrrMidHz + (kVrrAmpHz * std::sin(static_cast<core::f64>(frame) * kPhaseStepRad));
        const core::f64 dt_sec = 1.0 / hz;
        now_sec += dt_sec;

        auto_vrr_cadence.ObservePresentInterval(dt_sec, kNominalHz, false);
        const client::PacedPlan plan = pacer.PlanNextFrame(now_sec, kNominalHz, true);
        total_sim_ticks += plan.sim_ticks;

        CHECK(plan.vrr_active);
        CHECK(plan.motion_alpha >= 0.0);
        CHECK(plan.motion_alpha <= 1.0);
        CHECK(plan.sampled_deadline_sec == doctest::Approx(now_sec));
    }

    CHECK(pacer.Cadence().IsVrrActive());
    CHECK(auto_vrr_cadence.IsVrrActive());

    const auto expected_ticks = static_cast<core::u64>(std::floor((now_sec + 1.0e-9) / kSimTickSec));
    CHECK(total_sim_ticks == expected_ticks);
    CHECK(pacer.TotalSimTicks() == expected_ticks);

    const core::f64 accounted_sec = (static_cast<core::f64>(total_sim_ticks) * kSimTickSec) + pacer.AccumulatorSec();
    CHECK(std::abs(accounted_sec - now_sec) < kMaxPhaseDriftSec);
}

TEST_CASE("hosts/client FramePacer 144 Hz wake-up jitter probe keeps RefreshLiveMotionAlpha error below 0.01 ticks") {
    constexpr core::f64 kSimTickSec = 1.0 / 60.0;
    constexpr core::f64 kDisplayHz = 144.0;
    constexpr core::f64 kDisplayPeriodSec = 1.0 / kDisplayHz;
    constexpr core::u32 kProbeFrames = 720u;
    constexpr core::f64 kMaxAlphaErrorTicks = 0.01;
    constexpr std::array<core::f64, 8u> kSpikePatternSec{
        0.0, 0.0008, 0.0021, 0.0039, 0.0014, 0.0040, 0.0003, 0.0029,
    };

    client::FramePacer pacer;
    pacer.Configure(kSimTickSec, client::FramePacer::kDefaultMaxCatchupTicks);
    pacer.Reset(0.0, kDisplayHz);

    core::f64 max_alpha_err = 0.0;
    for (core::u32 frame = 1u; frame <= kProbeFrames; ++frame) {
        const core::f64 ideal_deadline_sec = static_cast<core::f64>(frame) * kDisplayPeriodSec;
        const core::f64 wakeup_jitter_sec = kSpikePatternSec[frame % kSpikePatternSec.size()];
        const core::f64 work_spike_sec = kSpikePatternSec[(frame + 3u) % kSpikePatternSec.size()];

        const client::PacedPlan plan = pacer.PlanNextFrame(ideal_deadline_sec + wakeup_jitter_sec, kDisplayHz, false);
        const core::f64 live_alpha =
            pacer.RefreshLiveMotionAlpha(plan, ideal_deadline_sec + wakeup_jitter_sec + work_spike_sec);

        const core::f64 ideal_ticks = ideal_deadline_sec / kSimTickSec;
        const core::f64 ideal_alpha = ideal_ticks - std::floor(ideal_ticks + 1.0e-9);
        const core::f64 wrapped_diff =
            std::min(std::abs(live_alpha - ideal_alpha), 1.0 - std::abs(live_alpha - ideal_alpha));
        max_alpha_err = std::max(max_alpha_err, wrapped_diff);

        CHECK(plan.sampled_deadline_sec > 0.0);
        CHECK_FALSE(plan.vrr_active);
        CHECK(wrapped_diff < kMaxAlphaErrorTicks);
    }

    CHECK_FALSE(pacer.Cadence().IsVrrActive());
    CHECK(max_alpha_err < kMaxAlphaErrorTicks);
}

TEST_CASE("hosts/client FocusInputGuard suppresses held buttons across focus loss, minimize, and gamepad reconnect") {
    constexpr core::u32 kBtnConfirm = client::InputKeyConfirm;
    constexpr core::u32 kBtnRight = client::InputKeyRight;
    constexpr core::u32 kBtnUp = client::InputKeyUp;
    constexpr core::u32 kBtnMenu = client::InputKeyMenu;
    constexpr core::u32 kBtnAction = client::InputKeyAction;

    client::FocusInputGuard guard;

    // 1. Normal focused input passes through.
    {
        const auto out = guard.Update(true, false, 1u, kBtnConfirm, kBtnConfirm, 0u);
        CHECK_FALSE(out.cleared);
        CHECK(out.held == kBtnConfirm);
        CHECK(out.pressed == kBtnConfirm);
        CHECK(out.repeated == 0u);
    }

    // 2. Focus loss while holding Confirm+Right clears and latches held buttons.
    {
        const auto lost = guard.Update(false, false, 1u, kBtnConfirm | kBtnRight, 0u, kBtnRight);
        CHECK(lost.cleared);
        CHECK((lost.held == 0u && lost.pressed == 0u && lost.repeated == 0u));

        // Focus restore while buttons are still physically held keeps them suppressed.
        const auto restored = guard.Update(true, false, 1u, kBtnConfirm | kBtnRight, kBtnConfirm, kBtnRight);
        CHECK(restored.cleared);
        CHECK((restored.held == 0u && restored.pressed == 0u && restored.repeated == 0u));

        const auto still_held = guard.Update(true, false, 1u, kBtnConfirm | kBtnRight, 0u, kBtnRight);
        CHECK_FALSE(still_held.cleared);
        CHECK((still_held.held == 0u && still_held.pressed == 0u && still_held.repeated == 0u));

        // Pressing an unrelated button (Up) succeeds immediately while Confirm+Right stay suppressed.
        const auto fresh_other = guard.Update(true, false, 1u, kBtnConfirm | kBtnRight | kBtnUp, kBtnUp, 0u);
        CHECK_FALSE(fresh_other.cleared);
        CHECK((fresh_other.held == kBtnUp && fresh_other.pressed == kBtnUp && fresh_other.repeated == 0u));

        // Releasing Confirm clears its suppression; fresh press resumes cleanly while Right stays suppressed.
        const auto released_confirm = guard.Update(true, false, 1u, kBtnRight, 0u, 0u);
        CHECK((released_confirm.held == 0u && released_confirm.pressed == 0u));

        const auto repressed_confirm = guard.Update(true, false, 1u, kBtnConfirm | kBtnRight, kBtnConfirm, 0u);
        CHECK_FALSE(repressed_confirm.cleared);
        CHECK((repressed_confirm.held == kBtnConfirm && repressed_confirm.pressed == kBtnConfirm));

        // Release everything to return to neutral.
        const auto neutral = guard.Update(true, false, 1u, 0u, 0u, 0u);
        CHECK((neutral.held == 0u && guard.SuppressedMask() == 0u));
    }

    // 3. Minimize and restore while holding Menu suppresses until released.
    {
        const auto min_out = guard.Update(true, true, 1u, kBtnMenu, kBtnMenu, 0u);
        CHECK(min_out.cleared);
        CHECK((min_out.held == 0u && min_out.pressed == 0u));

        const auto unmin_out = guard.Update(true, false, 1u, kBtnMenu, 0u, kBtnMenu);
        CHECK(unmin_out.cleared);
        CHECK((unmin_out.held == 0u && unmin_out.pressed == 0u && unmin_out.repeated == 0u));

        const auto held_after = guard.Update(true, false, 1u, kBtnMenu, 0u, kBtnMenu);
        CHECK((held_after.held == 0u && held_after.repeated == 0u));

        (void)guard.Update(true, false, 1u, 0u, 0u, 0u);
        const auto resumed = guard.Update(true, false, 1u, kBtnMenu, kBtnMenu, 0u);
        CHECK((!resumed.cleared && resumed.held == kBtnMenu && resumed.pressed == kBtnMenu));
    }

    // 4. Same-ID gamepad reconnect (monotonic generation bump) latches and suppresses held buttons until release.
    {
        const auto reconnected = guard.Update(true, false, 2u, kBtnAction | kBtnUp, kBtnAction, kBtnUp);
        CHECK(reconnected.cleared);
        CHECK((reconnected.held == 0u && reconnected.pressed == 0u && reconnected.repeated == 0u));

        const auto held_post_reconnect = guard.Update(true, false, 2u, kBtnAction | kBtnUp, 0u, kBtnUp);
        CHECK_FALSE(held_post_reconnect.cleared);
        CHECK((held_post_reconnect.held == 0u && held_post_reconnect.pressed == 0u &&
               held_post_reconnect.repeated == 0u));

        (void)guard.Update(true, false, 2u, 0u, 0u, 0u);
        const auto fresh_post_reconnect = guard.Update(true, false, 2u, kBtnAction, kBtnAction, 0u);
        CHECK_FALSE(fresh_post_reconnect.cleared);
        CHECK((fresh_post_reconnect.held == kBtnAction && fresh_post_reconnect.pressed == kBtnAction));
    }
}

TEST_CASE("hosts/client LiveHotReloadWatcher debounces and dispatches shader, mod/asset, and game module reloads") {
    namespace fs = std::filesystem;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("engine_live_watch_test_" + std::to_string(stamp));
    const fs::path shader_dir = root / "shaders";
    const fs::path mod_dir = root / "mods";
    const fs::path bin_dir = root / "bin";
    const fs::path game_so = bin_dir / "game.so";
    const fs::path unrelated = bin_dir / "notes.txt";
    fs::create_directories(shader_dir);
    fs::create_directories(mod_dir);
    fs::create_directories(bin_dir);

    auto write_text = [](const fs::path& p, std::string_view text) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        REQUIRE(out.good());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
    };
    write_text(shader_dir / "scene.frag.slang", "// v1\n");
    write_text(mod_dir / "control.luau", "return 1\n");
    write_text(game_so, "so-v1");
    write_text(unrelated, "ignore-v1");

    // 1. Debounce window suppresses immediate burst, then dispatches coalesced events after window elapses.
    {
        client::LiveHotReloadWatcher watcher(40u);
        REQUIRE(watcher.WatchShaderDir(shader_dir.string()));
        REQUIRE(watcher.WatchModOrAssetPath(mod_dir.string(), false));
        REQUIRE(watcher.WatchGameModule(game_so.string()));
        CHECK(watcher.Active());
        CHECK_FALSE(watcher.PollEvents().Any());

        write_text(shader_dir / "scene.frag.slang", "// v2\n");
        write_text(mod_dir / "control.luau", "return 2\n");
        write_text(game_so, "so-v2");

        // Immediately within debounce window -> suppressed.
        const auto suppressed = watcher.PollEvents();
        CHECK_FALSE(suppressed.Any());

        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        const auto dispatched = watcher.PollEvents();
        CHECK(dispatched.reload_shaders);
        CHECK(dispatched.reload_mods_and_assets);
        CHECK(dispatched.reload_game_module);
        CHECK(dispatched.changed_paths.size() >= 3u);

        // Subsequent poll without new writes is clean.
        CHECK_FALSE(watcher.PollEvents().Any());
        watcher.Stop();
        CHECK_FALSE(watcher.Active());
    }

    // 2. Unrelated sibling file edits in game.so directory must not trigger game module reload.
    {
        client::LiveHotReloadWatcher watcher(0u);
        REQUIRE(watcher.WatchGameModule(game_so.string()));
        CHECK_FALSE(watcher.PollEvents().Any());

        write_text(unrelated, "ignore-v2");
        const auto ignored = watcher.PollEvents();
        CHECK_FALSE(ignored.reload_game_module);
        CHECK_FALSE(ignored.Any());

        write_text(game_so, "so-v3");
        const auto game_hit = watcher.PollEvents();
        CHECK(game_hit.reload_game_module);
        CHECK_FALSE(game_hit.reload_shaders);
        CHECK_FALSE(game_hit.reload_mods_and_assets);
        watcher.Stop();
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST_CASE("hosts/client sim::IsResimulating suppresses SoundWorld cues and NotificationQueue toasts") {
    client::SoundWorld sound_world{48000u, 2u};
    core::AudioClip clip{};
    clip.sample_rate = 48000u;
    clip.channels = 1u;
    clip.pcm_interleaved.assign(128u, 0.25f);

    client::ui::NotificationQueue toasts{8u};
    sim::studio::PieCoordinator pie{};

    CHECK(sound_world.PlayClip(&clip, core::Vec3{0.0f}, 0.8f));
    CHECK(toasts.PushNotification({.locale_key = "toast.normal", .ttl_seconds = 3.0f}) != 0u);
    CHECK(toasts.Size() == 1u);

    {
        sim::studio::ScopedResimulation guard{pie};
        CHECK(sim::IsResimulating());
        CHECK_FALSE(sound_world.PlayClip(&clip, core::Vec3{0.0f}, 0.8f));
        CHECK(toasts.PushNotification({.locale_key = "toast.suppressed", .ttl_seconds = 3.0f}) == 0u);
        CHECK(toasts.Size() == 1u);
    }

    CHECK_FALSE(sim::IsResimulating());
    CHECK(sound_world.PlayClip(&clip, core::Vec3{0.0f}, 0.8f));
    CHECK(toasts.PushNotification({.locale_key = "toast.after", .ttl_seconds = 3.0f}) != 0u);
    CHECK(toasts.Size() == 2u);
}

TEST_CASE("hosts/client --dev-script / --dev-ipc / --dev-report CLI validation rejects --vanilla") {
    auto parse = [](std::initializer_list<const char*> args) {
        std::vector<core::Str> owned;
        std::vector<char*> argv;
        for (const char* a : args) owned.emplace_back(a);
        for (auto& s : owned) argv.push_back(s.data());
        return client::ParseOptions(static_cast<int>(argv.size()), argv.data());
    };

    const auto ok_script = parse(
        {"host", "--standalone", "--game", "fake.so", "--dev-script", "route.dev", "--dev-report", "out/report.json"});
    CHECK(ok_script.dev_script == "route.dev");
    CHECK(ok_script.dev_report == "out/report.json");
    CHECK(ok_script.dev_mode);
    CHECK_FALSE(ok_script.dev_ipc);

    const auto ok_ipc = parse({"host", "--standalone", "--game", "fake.so", "--dev-ipc"});
    CHECK(ok_ipc.dev_ipc);
    CHECK(ok_ipc.dev_mode);

    CHECK_THROWS_AS(parse({"host", "--standalone", "--game", "fake.so", "--vanilla", "--dev-script", "route.dev"}),
                    std::invalid_argument);
    CHECK_THROWS_AS(parse({"host", "--standalone", "--game", "fake.so", "--vanilla", "--dev-ipc"}),
                    std::invalid_argument);
}

TEST_CASE("hosts/client DevScriptRunner parses line/JSON/NDJSON, runs verbs, capture_all_spells, HUD, and IPC") {
    // 1. Line-based, JSON array, and NDJSON parsing.
    const auto line_steps = client::ParseDevScriptText("# comment\nwait_frames 2\nassert frames_stepped==2\n");
    REQUIRE(line_steps.has_value());
    REQUIRE(line_steps->size() == 2u);
    CHECK((*line_steps)[0].verb == "wait_frames");
    CHECK((*line_steps)[1].verb == "assert");

    const auto arr_steps =
        client::ParseDevScriptText(R"([{"cmd":"wait_frames","frames":3}, "metrics --json", {"cmd":"quit"}])");
    REQUIRE(arr_steps.has_value());
    REQUIRE(arr_steps->size() == 3u);
    CHECK((*arr_steps)[0].raw_line == "wait_frames 3");
    CHECK((*arr_steps)[2].verb == "quit");

    // 2. Full script execution with mock game DevCommandRegistry (including spell_catalog + spell_preview).
    sim::DevCommandRegistry game_reg;
    core::u32 tick_counter = 0u;
    core::u32 selected_spell = 0u;
    core::u32 cast_calls = 0u;
    (void)game_reg.RegisterPanel(
        {.id = "game_status", .title = "Game Status", .command = "status", .category = "game"});
    (void)game_reg.RegisterCommand(
        {.name = "status", .category = "inspect", .usage = "status"}, [&](const sim::DevCommandContext&) {
            core::json::Writer w{};
            w.BeginObject().Key("tick").value(tick_counter).Key("mode").value("Field").EndObject();
            return sim::DevCommandResult::Ok("ok: status", w.Take());
        });
    (void)game_reg.RegisterCommand({.name = "ab_toggle", .category = "render", .usage = "ab_toggle"},
                                   [](const sim::DevCommandContext&) {
                                       return sim::DevCommandResult::Ok("ok: ab_toggle", R"({"toggled":true})");
                                   });
    (void)game_reg.RegisterCommand(
        {.name = "vanilla", .category = "render", .usage = "vanilla <on|off>"},
        [](const sim::DevCommandContext&) { return sim::DevCommandResult::Ok("ok: vanilla", R"({"vanilla":true})"); });
    (void)game_reg.RegisterCommand(
        {.name = "spell_catalog", .category = "sandbox", .usage = "spell_catalog"}, [](const sim::DevCommandContext&) {
            return sim::DevCommandResult::Ok(
                "ok: catalog",
                R"({"total":2,"spells":[{"spell_id":70,"name":"flare","caster_role":"nina","encounter_id":36,"area_id":75,"camera_offset_y":45,"lead_in_ticks":2,"cast_ticks":3,"reaction_settle_ticks":2},{"spell_id":71,"name":"frost","caster_role":"nina","encounter_id":36,"area_id":75,"camera_offset_y":45,"lead_in_ticks":2,"cast_ticks":3,"reaction_settle_ticks":2}]})");
        });
    (void)game_reg.RegisterCommand({.name = "spell_preview", .category = "sandbox", .usage = "spell_preview"},
                                   [&](const sim::DevCommandContext& ctx) {
                                       core::StrView rest = ctx.args;
                                       const core::StrView act = sim::NextDevArg(rest);
                                       if (act == "select") {
                                           selected_spell = static_cast<core::u32>(
                                               std::strtoul(core::Str{sim::NextDevArg(rest)}.c_str(), nullptr, 10));
                                       } else if (act == "cast") {
                                           ++cast_calls;
                                       }
                                       core::json::Writer w{};
                                       w.BeginObject().Key("spell_id").value(selected_spell).EndObject();
                                       return sim::DevCommandResult::Ok("ok: spell_preview", w.Take());
                                   });

    core::u32 stepped_calls = 0u;
    client::DevScriptCallbacks cb{};
    cb.step_client = [&](client::Command c) {
        stepped_calls += c.frames;
        tick_counter += c.frames;
    };
    cb.exec_game_dev = [&](core::StrView cmd, core::Str& out) {
        out = game_reg.Execute(cmd);
        return true;
    };
    cb.pcm_out_path = "shots/audio.pcm";

    client::DevScriptRunner runner{std::move(cb)};
    CHECK(runner.HudRegistry().PanelCount() >= 2u);

    const auto script = client::ParseDevScriptText(R"(
        help --json
        assert ok==true
        panels --json
        register_panel custom_panel "Custom Panel" metrics
        wait_frames 2
        wait_until tick>=4 timeout 10
        input confirm 1
        capture_still shots/still.png
        capture_pair shots/before.png shots/after.png
        capture_all_spells shots/spells 70 71
        assert captures>=5
    )");
    REQUIRE(script.has_value());
    CHECK(runner.RunSteps(*script));
    CHECK_FALSE(runner.Failed());
    CHECK(runner.AssertionsPassed() >= 3u);
    CHECK(runner.AssertionsFailed() == 0u);
    CHECK(cast_calls == 4u);
    REQUIRE(runner.SpellCaptures().size() == 2u);
    CHECK(runner.SpellCaptures()[0].before_still.ends_with("_before.png"));
    CHECK(runner.SpellCaptures()[0].after_still.ends_with("_after.png"));
    CHECK(runner.SpellCaptures()[0].before_video.ends_with("_before.mp4"));
    CHECK(runner.SpellCaptures()[0].after_video.ends_with("_after.mp4"));
    CHECK(runner.SpellCaptures()[0].has_audio);
    CHECK(runner.SpellCaptures()[0].total_ticks == 7u);
    CHECK(stepped_calls >= 30u);

    // Dynamic panel registered into DebugHUDRegistry renders cleanly.
    client::DebugHUDContext hud_ctx{};
    runner.HudRegistry().RenderAll(hud_ctx);
    CHECK_FALSE(hud_ctx.lines.empty());

    // Report JSON is valid and contains steps, captures, spells, and panels.
    const auto report = core::json::ParseText(runner.BuildReportJson());
    REQUIRE((report.has_value() && report->IsObject()));
    CHECK(report->find("ok")->AsBool() == true);
    const auto* report_spells = report->find("spells")->AsArray();
    REQUIRE((report_spells != nullptr && report_spells->size() == 2u));
    const auto& sp0 = (*report_spells)[0];
    CHECK(sp0.find("caster")->AsString() == core::StrView{"nina"});
    CHECK(sp0.find("encounter_id")->AsU64() == 36u);
    CHECK(sp0.find("area_id")->AsU64() == 75u);
    CHECK(sp0.find("camera_offset_y")->AsI64() == 45);
    CHECK(sp0.find("has_audio")->AsBool() == true);
    CHECK(sp0.find("before_still")->AsString().has_value());
    CHECK(sp0.find("after_still")->AsString().has_value());
    CHECK(sp0.find("before_video")->AsString().has_value());
    CHECK(sp0.find("after_video")->AsString().has_value());
    CHECK(sp0.find("before_frames_dir")->AsString().has_value());
    CHECK(sp0.find("after_frames_dir")->AsString().has_value());
    CHECK(sp0.find("before_audio_pcm")->AsString().has_value());
    CHECK(sp0.find("after_audio_pcm")->AsString().has_value());
    CHECK(sp0.find("lead_in_ticks")->AsU64() == 2u);
    CHECK(sp0.find("cast_ticks")->AsU64() == 3u);
    CHECK(sp0.find("reaction_settle_ticks")->AsU64() == 2u);
    CHECK(sp0.find("total_ticks")->AsU64() == 7u);
    CHECK(sp0.find("duration_sec")->AsF64().has_value());

    // 3. Interactive NDJSON IPC loop flushes one JSON envelope per line and tracks failed asserts.
    std::istringstream ipc_in(
        "{\"cmd\":\"help --json\"}\n{\"cmd\":\"assert\",\"field\":\"ok\",\"equals\":false}\n{\"cmd\":\"quit\"}\n");
    std::ostringstream ipc_out;
    CHECK_FALSE(runner.RunIpcLoop(ipc_in, ipc_out));
    CHECK(runner.Failed());
    CHECK(runner.QuitRequested());
    CHECK(ipc_out.str().find("\"ok\":false") != core::Str::npos);
}
