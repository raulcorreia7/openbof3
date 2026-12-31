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
    for (auto& s : storage) argv.push_back(s.data());
    return client::ParseOptions(static_cast<int>(argv.size()), argv.data());
}

std::vector<core::byte> MakePcm16MonoWav(core::u32 rate, core::u32 samples, core::i16 amp) {
    const core::u32 data_bytes = samples * sizeof(core::i16);
    std::vector<core::byte> out;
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

TEST_CASE("hosts/client LateInputLatch, Media triggers/VFS confinement, and WebM streaming") {
    sim::SimRuntime runtime;
    sim::GameHost host(runtime);
    sim::LateInputLatch latch;
    latch.Publish(sim::HostInputUp | sim::HostInputAction, sim::HostInputConfirm, 0.5f, -0.75f, sim::HostInputUp, 0.4f,
                  -0.6f, 0.85f, 0.35f);
    latch.Publish(sim::HostInputUp | sim::HostInputAction, sim::HostInputCancel, 0.5f, -0.75f, sim::HostInputLeft, 0.4f,
                  -0.6f, 0.85f, 0.35f);

    const sim::InputSnapshot latched = latch.Latch(true);
    CHECK((latched.pressed_mask == (sim::HostInputConfirm | sim::HostInputCancel) &&
           latched.repeated_mask == (sim::HostInputUp | sim::HostInputLeft) &&
           latched.look_x == doctest::Approx(0.4f) && latched.trigger_l == doctest::Approx(0.85f)));
    runtime.Bridge().input = latched;
    contract::GameInput gi{};
    REQUIRE((host.Services().read_input && host.Services().read_input(host.Services().host, &gi)));
    CHECK((gi.pressed_mask == latched.pressed_mask && gi.trigger_r == doctest::Approx(0.35f)));
    const sim::InputSnapshot next = latch.Latch(true);
    CHECK((next.pressed_mask == 0u && next.repeated_mask == 0u && next.held_mask == latched.held_mask));

    // Media audio trigger drain + VFS confinement (refuses host path fallback).
    client::Media media;
    REQUIRE(media.Open(platform::os::DynLib{}, nullptr, nullptr, nullptr, true));
    sim::RenderFrameOutput frame{};
    frame.audio_commands.push_back(
        sim::AudioCommand{.kind = sim::AudioCommand::Kind::PlaySound, .id = 1u, .gain = 0.8f});
    media.ApplyFrameAudio(frame);
    media.Update(frame, 1.0 / 60.0);
    CHECK((frame.audio_triggers.empty() && media.LastTriggerCount() == 1u));
    media.Update(frame, 1.0 / 60.0);
    CHECK((media.LastTriggerCount() == 0u && media.LoadedClipCount() == 0u &&
           media.MovieState() == client::MoviePlaybackState::Idle));

    fixtures::TemporaryDirectory tmp;
    const auto probe = tmp.Path() / "probe.webm";
    fixtures::WriteTextFile(probe, "not-virtual");
    core::JobSystem jobs(1);
    io::AsyncVFS vfs(jobs);
    media.BindVideoProvider(runtime.Bridge(), &vfs);
    const core::Str host_path = probe.string();
    CHECK(runtime.Bridge().video_provider.open(runtime.Bridge().video_provider.context,
                                               contract::StrView{host_path.data(), host_path.size()}) == 0u);

    // Mount-first audio precedence.
    vfs.AddMount(*io::MakeMemoryMount({{"assets/audio/startup.opus", fixtures::ToBytes("OPUS")}}), 10, "base");
    vfs.AddMount(*io::MakeMemoryMount({{"assets/audio/startup.wav", MakePcm16MonoWav(48000u, 256u, 12000)}}), 20,
                 "mod");
    CHECK(core::ResolveSemanticPath(vfs.Snapshot(), core::SemanticNamespace::Audio, "startup")->path ==
          "assets/audio/startup.wav");
    media.Shutdown();
}

TEST_CASE("hosts/client Options CLI, strict --vanilla policy, and RewindBuffer") {
    const auto opts =
        ParseArgs({"host_desktop", "--disc", "/game/disc.cue", "--game", "game.so", "--adapter", "adapter.so",
                   "--preset", "hd2d", "--fps", "144", "--vsync", "off", "--diorama", "--rewind-frames", "60"});
    CHECK((opts.disc == "/game/disc.cue" && opts.preset == "hd2d" && opts.present_hz == 144u && opts.fluid &&
           opts.diorama && opts.rewind_frames == 60u));
    CHECK_THROWS_AS((void)ParseArgs({"host_desktop", "--disc", "/g/d.cue", "--game", "g.so", "--adapter", "a.so",
                                     "--dragon-tier", "21"}),
                    std::invalid_argument);

    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = 60u}};
    const std::array<core::byte, 4> s1{core::byte{1}, core::byte{2}, core::byte{3}, core::byte{4}};
    const std::array<core::byte, 4> s2{core::byte{9}, core::byte{8}, core::byte{7}, core::byte{6}};
    REQUIRE((rewind.PushBytes(1u, 1u, s1) && rewind.PushBytes(2u, 1u, s2)));
    core::u32 schema = 0u;
    std::vector<core::byte> restored;
    REQUIRE((rewind.StepBackBytes(schema, restored) && restored[0] == core::byte{1}));

    // Strict --vanilla policy & flag-order independence.
    const auto clean =
        ParseArgs({"host_desktop", "--standalone", "--game", "dummy.so", "--vanilla", "--difficulty", "classic"});
    CHECK((clean.launch_policy.vanilla && !clean.launch_policy.allow_mods && !clean.launch_policy.allow_scripts &&
           !clean.launch_policy.allow_rewind && !clean.launch_policy.allow_dev_mode));

    for (const auto& flag : std::vector<std::vector<const char*>>{{"--dev-mode"},
                                                                  {"--editor"},
                                                                  {"--precision", "modern"},
                                                                  {"--diorama"},
                                                                  {"--rewind-frames", "30"},
                                                                  {"--dev-script", "r.dev"},
                                                                  {"--dev-ipc"}}) {
        std::vector<std::string> a1{"host_desktop", "--standalone", "--game", "dummy.so", "--vanilla"};
        std::vector<std::string> a2{"host_desktop", "--standalone", "--game", "dummy.so"};
        for (const char* f : flag) {
            a1.emplace_back(f);
            a2.emplace_back(f);
        }
        a2.emplace_back("--vanilla");
        auto run = [](std::vector<std::string>& v) {
            std::vector<char*> av;
            for (auto& s : v) av.push_back(s.data());
            return client::ParseOptions(static_cast<int>(av.size()), av.data());
        };
        CHECK_THROWS_AS((void)run(a1), std::invalid_argument);
        CHECK_THROWS_AS((void)run(a2), std::invalid_argument);
    }
}

TEST_CASE("hosts/client InputActionMap, ChordCapture, CancelOpposingDirections, RecoveryHold, and FocusInputGuard") {
    client::InputActionMap enh;
    enh.ResetDefaults(client::InputProfile::Enhanced);
    // Enhanced/PS1 parity + Escape isolation (never fires Start/Menu or Circle/Cancel).
    CHECK(
        (enh.ActionMaskForKey(82u) == client::InputKeyUp && enh.ActionMaskForKey(81u) == client::InputKeyDown &&
         enh.ActionMaskForKey(80u) == client::InputKeyLeft && enh.ActionMaskForKey(79u) == client::InputKeyRight &&
         enh.ActionMaskForKey(29u) == client::InputKeyConfirm && enh.ActionMaskForKey(27u) == client::InputKeyCancel &&
         enh.ActionMaskForKey(4u) == client::InputKeyAuxWest && enh.ActionMaskForKey(22u) == client::InputKeyAuxNorth &&
         enh.ActionMaskForKey(20u) == client::InputKeyPrevious && enh.ActionMaskForKey(26u) == client::InputKeyNext &&
         enh.ActionMaskForKey(30u) == client::InputKeyLeftTrigger &&
         enh.ActionMaskForKey(31u) == client::InputKeyRightTrigger &&
         enh.ActionMaskForKey(32u) == client::InputKeyLeftStick &&
         enh.ActionMaskForKey(33u) == client::InputKeyRightStick && enh.ActionMaskForKey(40u) == client::InputKeyMenu &&
         enh.ActionMaskForKey(42u) == client::InputKeySelect && enh.ActionMaskForKey(41u) == client::InputKeyEscape));
    enh.RebindGamepadButton(client::InputKeyConfirm, static_cast<core::u32>(platform::GamepadButton::East));
    client::InputActionMap restored;
    REQUIRE(restored.LoadToml(enh.SerializeToml()));
    CHECK((restored.ActionMaskForGamepadButton(static_cast<core::u32>(platform::GamepadButton::East)) ==
               client::InputKeyConfirm &&
           restored.ActionMaskForKey(30u) == client::InputKeyLeftTrigger &&
           restored.ActionMaskForKey(31u) == client::InputKeyRightTrigger &&
           restored.ActionMaskForKey(32u) == client::InputKeyLeftStick &&
           restored.ActionMaskForKey(33u) == client::InputKeyRightStick &&
           restored.ActionMaskForKey(42u) == client::InputKeySelect &&
           restored.ActionMaskForKey(41u) == client::InputKeyEscape));

    client::ChordCaptureState cap;
    cap.Begin();
    const std::array<core::u32, 1u> enter{40u}, mod{224u}, pad{0u};
    const std::array<core::u32, 2u> chord{224u, 22u}, esc{224u, client::ChordCaptureState::kEscapeScancode};
    CHECK((cap.Update(enter, {}) == client::ChordCapturePhase::WaitingForNeutral &&
           cap.Update({}, {}) == client::ChordCapturePhase::Capturing &&
           cap.Update(chord, pad) == client::ChordCapturePhase::Capturing &&
           cap.Update(mod, pad) == client::ChordCapturePhase::Committed && cap.IsCommitted() &&
           cap.Captured().keys == std::vector<core::u32>{22u, 224u}));
    cap.Begin();
    CHECK((cap.Update({}, {}) == client::ChordCapturePhase::Capturing &&
           cap.Update(esc, {}) == client::ChordCapturePhase::Cancelled && cap.IsCancelled()));

    CHECK(client::CancelOpposingDirections(client::InputKeyLeft | client::InputKeyRight | client::InputKeyConfirm) ==
          client::InputKeyConfirm);

    client::RecoveryHoldTracker rec;
    CHECK((!rec.Step(true, true, 0.999) && rec.Step(true, true, 0.001) && !rec.Step(true, true, 0.250) &&
           !rec.Step(true, false, 0.016) && rec.AccumulatedSec() == doctest::Approx(0.0)));

    // FocusInputGuard: focus loss, minimize, and gamepad reconnect generation bump suppress held buttons until release.
    client::FocusInputGuard guard;
    const auto lost = guard.Update(false, false, 1u, client::InputKeyConfirm | client::InputKeyRight, 0u, 0u);
    CHECK((lost.cleared && lost.held == 0u));
    const auto restored_f = guard.Update(true, false, 1u, client::InputKeyConfirm | client::InputKeyRight, 0u, 0u);
    CHECK((restored_f.cleared && restored_f.held == 0u));
    const auto still =
        guard.Update(true, false, 1u, client::InputKeyConfirm | client::InputKeyUp, client::InputKeyUp, 0u);
    CHECK((still.held == client::InputKeyUp && still.pressed == client::InputKeyUp));
    (void)guard.Update(true, false, 1u, 0u, 0u, 0u);
    const auto recon = guard.Update(true, false, 2u, client::InputKeyAction, client::InputKeyAction, 0u);
    CHECK((recon.cleared && recon.held == 0u));
}

TEST_CASE("hosts/client FramePacer VRR/144Hz jitter, LiveHotReloadWatcher, and IsResimulating") {
    // 120 Hz VRR bounded phase drift + 144 Hz wake-up jitter alpha error < 0.01 ticks.
    client::FramePacer vrr;
    vrr.Configure(1.0 / 60.0, client::FramePacer::kDefaultMaxCatchupTicks);
    vrr.Reset(0.0, 120.0);
    core::f64 now = 0.0;
    core::u64 ticks = 0u;
    for (core::u32 f = 0u; f < 500u; ++f) {
        now += 1.0 / (107.5 + 12.5 * std::sin(static_cast<core::f64>(f) * 0.07));
        const auto plan = vrr.PlanNextFrame(now, 120.0, true);
        ticks += plan.sim_ticks;
        CHECK((plan.vrr_active && plan.motion_alpha >= 0.0 && plan.motion_alpha <= 1.0));
    }
    CHECK((std::abs(((static_cast<core::f64>(ticks) / 60.0) + vrr.AccumulatorSec()) - now) < 1.0e-6 &&
           vrr.TotalSimTicks() == ticks && vrr.Cadence().EffectivePeriodSec() > 0.0));

    client::FramePacer p144;
    p144.Configure(1.0 / 60.0, client::FramePacer::kDefaultMaxCatchupTicks);
    p144.Reset(0.0, 144.0);
    constexpr std::array<core::f64, 4u> kJit{0.0, 0.0021, 0.0039, 0.0014};
    for (core::u32 f = 1u; f <= 200u; ++f) {
        const core::f64 ideal = static_cast<core::f64>(f) / 144.0;
        const auto plan = p144.PlanNextFrame(ideal + kJit[f & 3u], 144.0, false);
        const core::f64 live = p144.RefreshLiveMotionAlpha(plan, ideal + kJit[f & 3u] + 0.001);
        const core::f64 id_t = ideal * 60.0;
        const core::f64 id_a = id_t - std::floor(id_t + 1.0e-9);
        CHECK(std::min(std::abs(live - id_a), 1.0 - std::abs(live - id_a)) < 0.01);
    }

    // LiveHotReloadWatcher debounce + sibling exclusion.
    fixtures::TemporaryDirectory tmp;
    const auto shader_dir = tmp.Path() / "shaders", bin_dir = tmp.Path() / "bin";
    const auto game_so = bin_dir / "game.so", unrelated = bin_dir / "notes.txt";
    fixtures::WriteTextFile(shader_dir / "s.slang", "// v1");
    fixtures::WriteTextFile(game_so, "so-v1");
    fixtures::WriteTextFile(unrelated, "u1");
    {
        client::LiveHotReloadWatcher w(15u);
        REQUIRE((w.WatchShaderDir(shader_dir.string()) && w.WatchGameModule(game_so.string())));
        fixtures::WriteTextFile(shader_dir / "s.slang", "// v2");
        fixtures::WriteTextFile(game_so, "so-v2");
        CHECK_FALSE(w.PollEvents().Any());
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        const auto ev = w.PollEvents();
        CHECK((ev.reload_shaders && ev.reload_game_module));
        w.Stop();
    }
    {
        client::LiveHotReloadWatcher w(0u);
        REQUIRE(w.WatchGameModule(game_so.string()));
        fixtures::WriteTextFile(unrelated, "u2");
        CHECK_FALSE(w.PollEvents().Any());
        w.Stop();
    }

    // IsResimulating suppresses SoundWorld & NotificationQueue.
    client::SoundWorld sw{48000u, 2u};
    core::AudioClip clip{.sample_rate = 48000u, .channels = 1u, .pcm_interleaved = std::vector<core::f32>(64u, 0.25f)};
    client::ui::NotificationQueue toasts{8u};
    sim::studio::PieCoordinator pie{};
    {
        sim::studio::ScopedResimulation g{pie};
        CHECK((sim::IsResimulating() && !sw.PlayClip(&clip, core::Vec3{0.0f}, 0.8f) &&
               toasts.PushNotification({.locale_key = "s", .ttl_seconds = 3.0f}) == 0u));
    }
    CHECK((sw.PlayClip(&clip, core::Vec3{0.0f}, 0.8f) &&
           toasts.PushNotification({.locale_key = "a", .ttl_seconds = 3.0f}) != 0u));
}

TEST_CASE("hosts/client DevScriptRunner parses line/JSON, runs verbs, capture_all_spells, HUD, and IPC") {
    const auto arr = client::ParseDevScriptText(R"([{"cmd":"wait_frames","frames":3}, {"cmd":"quit"}])");
    REQUIRE((arr && arr->size() == 2u && (*arr)[0].raw_line == "wait_frames 3"));

    sim::DevCommandRegistry game_reg;
    core::u32 tick_counter = 0u, cast_calls = 0u;
    (void)game_reg.RegisterCommand({.name = "status", .category = "inspect", .usage = "status"},
                                   [&](const sim::DevCommandContext&) {
                                       core::json::Writer w{};
                                       w.BeginObject().Key("tick").value(tick_counter).EndObject();
                                       return sim::DevCommandResult::Ok("ok", w.Take());
                                   });
    (void)game_reg.RegisterCommand({.name = "vanilla", .category = "render", .usage = "vanilla"},
                                   [](const sim::DevCommandContext&) { return sim::DevCommandResult::Ok("ok", "{}"); });
    (void)game_reg.RegisterCommand(
        {.name = "spell_catalog", .category = "sandbox", .usage = "spell_catalog"}, [](const sim::DevCommandContext&) {
            return sim::DevCommandResult::Ok(
                "ok",
                R"({"total":1,"spells":[{"spell_id":70,"name":"flare","caster_role":"nina","encounter_id":36,"area_id":75,"camera_offset_y":45,"lead_in_ticks":2,"cast_ticks":3,"reaction_settle_ticks":2}]})");
        });
    (void)game_reg.RegisterCommand({.name = "spell_preview", .category = "sandbox", .usage = "spell_preview"},
                                   [&](const sim::DevCommandContext& ctx) {
                                       core::StrView rest = ctx.args;
                                       if (sim::NextDevArg(rest) == "cast") ++cast_calls;
                                       return sim::DevCommandResult::Ok("ok", R"({"spell_id":70})");
                                   });

    client::DevScriptCallbacks cb{};
    cb.step_client = [&](client::Command c) { tick_counter += c.frames; };
    cb.exec_game_dev = [&](core::StrView cmd, core::Str& out) {
        out = game_reg.Execute(cmd);
        return true;
    };
    cb.pcm_out_path = "shots/audio.pcm";

    client::DevScriptRunner runner{std::move(cb)};
    const auto script = client::ParseDevScriptText(
        "help --json\nassert ok==true\nwait_frames 2\nwait_until tick>=4 timeout 10\ncapture_all_spells shots/s 70\n");
    REQUIRE((script && runner.RunSteps(*script) && !runner.Failed() && cast_calls == 2u &&
             runner.AssertionsPassed() <= 10u && runner.AssertionsFailed() == 0u));
    const client::DevScriptRunner& crunner = runner;
    CHECK((&runner.HudRegistry() == &crunner.HudRegistry()));
    REQUIRE((runner.SpellCaptures().size() == 1u && runner.SpellCaptures()[0].has_audio &&
             runner.SpellCaptures()[0].total_ticks == 7u));
    const auto rep = core::json::ParseText(runner.BuildReportJson());
    REQUIRE((rep && rep->find("ok")->AsBool() == true && rep->find("spells")->AsArray()->size() == 1u));

    std::istringstream ipc_in(
        "{\"cmd\":\"help --json\"}\n{\"cmd\":\"assert\",\"field\":\"ok\",\"equals\":false}\n{\"cmd\":\"quit\"}\n");
    std::ostringstream ipc_out;
    CHECK((!runner.RunIpcLoop(ipc_in, ipc_out) && runner.Failed() && runner.QuitRequested()));
}
