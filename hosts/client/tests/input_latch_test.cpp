#include <engine/client/interpolation.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/rewind.hpp>

#include "../app/options.hpp"
#include "../media.hpp"

#include <cstdlib>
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
    REQUIRE(media.Open(core::DynLib{}, nullptr, nullptr, nullptr, true));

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

TEST_CASE("hosts/client Options parses --rewind-frames and --ui-rml and RewindBuffer steps back world state") {
    char arg0[] = "host_desktop";
    char arg1[] = "--standalone";
    char arg2[] = "--game";
    char arg3[] = "dummy.so";
    char arg4[] = "--rewind-frames";
    char arg5[] = "60";
    char arg6[] = "--ui-rml";
    char arg7[] = "hud.rml";
    char* argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, arg7};
    const client::Options opts = client::ParseOptions(8, argv);
    CHECK(opts.rewind_frames == 60u);
    CHECK(opts.ui_rml == "hud.rml");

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
