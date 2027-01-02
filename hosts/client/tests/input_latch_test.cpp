#include <engine/client/editor/platform.hpp>
#include <engine/client/render/frame_pacer.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/save_share.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/late_input_latch.hpp>
#include <engine/sim/rewind.hpp>

#include "../../profile_cards.hpp"
#include "../app/client.hpp"
#include "../app/client_save_share.hpp"
#include "../app/dev_script_runner.hpp"
#include "../app/options.hpp"
#include "../media.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <format>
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

TEST_CASE("hosts/client startup cook tracks same-size UI replacements across restarts") {
    using namespace std::string_view_literals;
    // Two exact WebP encodings of the same synthetic 2x1 pixels, at efforts 6 and 0.
    constexpr auto kWebpA = "RIFF\x22\0\0\0WEBPVP8L\x15\0\0\0\x2f\x01\0\0\0\x0f\xf0\x4c\xde\x5b\xed\x5e"
                            "\xa4\x6a\xfe\x43\x0b\x19\xd1\xff\0\0"sv;
    constexpr auto kWebpB = "RIFF\x22\0\0\0WEBPVP8L\x16\0\0\0\x2f\x01\0\0\0\x0f\x70\xa2\xaa\x47\xa8\xfe"
                            "\x6e\x75\xfe\x23\x0d\x15\x88\xe8\x7f\0"sv;
    fixtures::TemporaryDirectory profile;
    core::JobSystem jobs(1);
    client::Options options{};
    options.profile = profile.Path().string();
    options.standalone = true;
    constexpr core::StrView kPath = "ui/chrome/test.png";
    constexpr core::StrView kCooked = "legacy-cooked/ui/chrome/test.png";
    constexpr core::usize kReadLimit = 1024u;
    core::usize first_size = 0u;
    const auto boot = [&](core::byte red, core::StrView webp, bool precooked, bool warm) {
        std::vector<core::byte> rgba(2u * 2u * 4u, core::byte{0xff});
        rgba.front() = red;
        auto png = core::EncodePNG(2u, 2u, rgba);
        REQUIRE(png);
        if (first_size == 0u) first_size = png->size();
        REQUIRE(png->size() == first_size);
        std::vector<io::NamedBytes> files{{core::Str{kPath}, *png}, {"ui/chrome/test.webp", fixtures::ToBytes(webp)}};
        if (precooked) files.push_back({"legacy-cooked/ui/chrome/icons_8x8.png", *png});
        auto mount = io::MakeMemoryMount(std::move(files));
        REQUIRE(mount);
        io::AsyncVFS vfs(jobs);
        vfs.AddMount(*mount, 0, "test");
        core::cook::StartupAssetCooker cooker;
        core::cook::CookRunSummary summary{};
        client::RunClientStartupAssetCook(vfs, cooker, options, summary);
        CHECK(summary.warm_boot_fast_path == warm);
        const auto has_fallback = std::ranges::any_of(
            cooker.InspectCatalog(), [](const auto& asset) { return asset.virtual_path == "ui/chrome/icons_8x8.png"; });
        CHECK(has_fallback != precooked);
        auto bytes = io::ReadText(vfs.Snapshot(), kCooked, kReadLimit);
        REQUIRE(bytes);
        auto result = core::DecodeImage(std::as_bytes(std::span{*bytes}));
        REQUIRE(result);
        CHECK(result->rgba8 == rgba);
        auto saved = io::ReadText(vfs.Snapshot(), "legacy-cooked/ui/chrome/test.webp", kReadLimit);
        REQUIRE(saved);
        CHECK(*saved == webp);
        const auto& catalog = cooker.InspectCatalog();
        const auto record =
            std::ranges::find(catalog, "ui/chrome/test.webp", &core::cook::CookedAssetRecord::virtual_path);
        REQUIRE(record != catalog.end());
        CHECK(record->output_format == "webp");
    };
    boot(core::byte{17}, kWebpA, false, false);
    boot(core::byte{71}, kWebpA, false, false);
    boot(core::byte{71}, kWebpA, false, true);
    boot(core::byte{71}, kWebpB, false, false);
    boot(core::byte{71}, kWebpB, true, false);
    boot(core::byte{71}, kWebpB, true, true);
}

TEST_CASE("hosts/client profile card import waits for activation and slots persist independently") {
    fixtures::TemporaryDirectory profile;
    const auto source = profile.Path() / "import.MCR";
    const auto first = profile.Path() / "saves/card1.mcr";
    const auto second = profile.Path() / "saves/card2.mcr";
    constexpr core::usize kSize = 128u * 1024u;
    const std::vector<core::byte> original(kSize, core::byte{1});
    const std::vector<core::byte> imported(kSize, core::byte{2});
    fixtures::WriteBinaryFile(first, original);
    fixtures::WriteBinaryFile(source, imported);

    sim::SimRuntime world;
    sim::GameHost host{world};
    const auto& services = host.Services();
    CHECK_FALSE(contract::SupportsProfileSaves(&services));
    const auto cards = hosts::ProfileCards::Bind(host, profile.Path().string(), {}, source.string());
    REQUIRE(contract::SupportsProfileSaves(&services));
    auto legacy = services;
    auto prefix = *services.vfs;
    legacy.vfs = &prefix;
    prefix.struct_size = offsetof(contract::VFSServiceTable, read_save);
    CHECK((contract::SupportsVfsReadRange(&legacy) && !contract::SupportsProfileSaves(&legacy)));
    prefix.struct_size = sizeof(prefix);
    prefix.write_save = nullptr;
    CHECK_FALSE(contract::SupportsProfileSaves(&legacy));
    prefix.write_save = services.vfs->write_save;
    prefix.read_save = nullptr;
    CHECK_FALSE(contract::SupportsProfileSaves(&legacy));
    static const contract::GameModuleContract module = [] {
        contract::GameModuleContract api{};
        api.abi_version = contract::kContractABIVersion;
        api.struct_size = sizeof(api);
        api.game_id = "profile-test";
        api.on_load = [](const contract::HostServiceTable* svc, bool) {
            std::vector<core::u8> image(kSize);
            bool present = false;
            return svc->vfs->read_save(svc->host, 0u, image.data(), image.size(), &present) && present &&
                   image.front() == 2u && !svc->vfs->write_save(svc->host, 1u, image.data(), image.size());
        };
        return api;
    }();
    REQUIRE(host.LoadStatic([] { return &module; }));
    CHECK_FALSE(host.SetProfileSaves({}));
    CHECK(fixtures::ReadHostFile(first) == original);
    CHECK_FALSE(std::filesystem::exists(second));
    cards->CommitImport();
    CHECK(fixtures::ReadHostFile(first) == imported);
    std::vector<core::u8> bytes(kSize, 1u);
    const auto write = services.vfs->write_save;
    CHECK_FALSE(write(services.host, 0u, bytes.data(), bytes.size() - 1u));
    CHECK_FALSE(write(services.host, 2u, bytes.data(), bytes.size()));
    REQUIRE(write(services.host, 1u, bytes.data(), bytes.size()));
    host.Unload();
    CHECK_FALSE(write(services.host, 0u, bytes.data(), bytes.size()));
    CHECK(fixtures::ReadHostFile(first) == imported);
    CHECK(fixtures::ReadHostFile(second) == original);
    CHECK(fixtures::ReadHostFile(source) == imported);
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
            av.reserve(v.size());
            for (auto& s : v) av.push_back(s.data());
            return client::ParseOptions(static_cast<int>(av.size()), av.data());
        };
        CHECK_THROWS_AS((void)run(a1), std::invalid_argument);
        CHECK_THROWS_AS((void)run(a2), std::invalid_argument);
    }
}

TEST_CASE("hosts/client ChordCapture, CancelOpposingDirections, RecoveryHold, and FocusInputGuard") {
    client::ChordCaptureState cap;
    cap.Begin();
    const std::array<core::u32, 1u> enter{40u};
    const std::array<core::u32, 1u> mod{224u};
    const std::array<core::u32, 1u> pad{0u};
    const std::array<core::u32, 2u> chord{224u, 22u};
    const std::array<core::u32, 2u> esc{224u, client::ChordCaptureState::kEscapeScancode};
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

TEST_CASE("hosts/client FramePacer bounds VRR drift and wake-up jitter") {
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

    // A slightly early wake must not freeze a frame and double the next motion sample.
    for (const double hz : {120.0, 144.0, 240.0, 480.0}) {
        client::FramePacer pacer;
        pacer.Reset(0.0, hz);
        double previous = 0.0;
        for (int frame = 1; frame <= 48; ++frame) {
            const double early = frame % 4 == 2 ? 0.25 : -0.125;
            const auto plan = pacer.PlanNextFrame((frame - early) / hz, hz, false);
            const double sample = static_cast<double>(pacer.TotalSimTicks()) + plan.motion_alpha;
            REQUIRE(sample - previous == doctest::Approx(60.0 / hz));
            const auto repeat = pacer.PlanNextFrame((frame - early) / hz, hz, false);
            CHECK((repeat.sim_ticks == 0 && repeat.motion_alpha == plan.motion_alpha));
            previous = sample;
        }
        const auto stall = pacer.PlanNextFrame(1.0, hz, true);
        CHECK(stall.sim_ticks == client::FramePacer::kDefaultMaxCatchupTicks);
        CHECK(stall.motion_alpha < 1.0);
        CHECK(pacer.PlanNextFrame(1.0, hz, true).sim_ticks == 0u);
    }
}

TEST_CASE("hosts/client reload keeps the disc and rolls back both mutable mount views") {
    const fixtures::TemporaryDirectory tmp;
    const auto disc = tmp.Path() / "data";
    fixtures::WriteTextFile(disc / "boot.bin", "original");
    const auto mod = tmp.Path() / "patch";
    const auto write_pack = [&](core::StrView name) {
        fixtures::WriteTextFile(mod / "pack.toml",
                                std::format("[pack]\nformat_version = 1\nid = \"{}\"\nversion = \"1.0.0\"\n"
                                            "sdk_api_version = \"1.0\"\ntype = \"base\"\n",
                                            name));
        fixtures::WriteTextFile(mod / "item.txt", name);
    };
    write_pack("first");
    client::Options options{};
    options.disc = core::PathToUtf8(disc);
    options.packs = {core::PathToUtf8(mod)};
    core::JobSystem jobs{1u};
    io::AsyncVFS vfs{jobs};
    client::ClientMounts mounts;
    sim::SimRuntime world;
    sim::GameHost host{world};
    host.SetPackVfs(mounts.Open(vfs, options));
    const auto initial = vfs.Snapshot();
    const auto disc_entry = initial.Resolve("disc/boot.bin");
    REQUIRE(disc_entry.has_value());
    const auto find_source = [](const io::Vfs& snapshot) {
        const auto entry = snapshot.Resolve("disc/boot.bin");
        REQUIRE(entry.has_value());
        const auto slots = snapshot.Mounts();
        const auto found = std::ranges::find(slots, entry->mount, &io::Vfs::Slot::id);
        REQUIRE(found != slots.end());
        return found->provider;
    };
    const auto first_source = find_source(initial);
    const auto original_path = tmp.Path() / "original";
    std::filesystem::rename(mod, original_path);
    write_pack("second");
    CHECK_FALSE(mounts.Reload(vfs, host, options));
    CHECK(io::ReadText(vfs.Snapshot(), "item.txt", 32u) == "first");
    CHECK(io::ReadText(vfs.Snapshot(), "mods/.pack_order", 32u) == "mods/first\n");
    static const contract::GameModuleContract module = [] {
        contract::GameModuleContract api{};
        api.abi_version = contract::kContractABIVersion;
        api.struct_size = sizeof(api);
        api.game_id = "mount-test";
        api.on_load = [](const contract::HostServiceTable*, bool) { return true; };
        api.reload_mods = [](const contract::HostServiceTable*, const contract::StrView*, core::usize count) {
            return count == 1u;
        };
        return api;
    }();
    REQUIRE(host.LoadStatic([] { return &module; }));
    REQUIRE(mounts.Reload(vfs, host, options));
    CHECK(find_source(vfs.Snapshot()) == first_source);
    CHECK(io::ReadText(vfs.Snapshot(), "item.txt", 32u) == "second");
    CHECK(io::ReadText(vfs.Snapshot(), "mods/.pack_order", 32u) == "mods/second\n");
    fixtures::WriteTextFile(mod / "pack.toml", "invalid");
    CHECK_FALSE(mounts.Reload(vfs, host, options));
    CHECK(find_source(vfs.Snapshot()) == first_source);
}

TEST_CASE("hosts/client explicit hot reload excludes vanilla and deterministic replay") {
    const auto live = ParseArgs({"client", "--standalone", "--game", "test.so", "--hot-reload", "--offscreen"});
    CHECK(live.hot_reload);
    const auto editor = ParseArgs({"client", "--standalone", "--game", "test.so", "--watch-game", "src"});
    CHECK((editor.hot_reload && editor.watch_game == "src"));
    const auto original = ParseArgs({"client", "--standalone", "--game", "test.so", "--hot-reload", "--vanilla"});
    CHECK_FALSE(original.hot_reload);
    const auto replay =
        ParseArgs({"client", "--standalone", "--game", "test.so", "--hot-reload", "--input", "demo.txt"});
    CHECK_FALSE(replay.hot_reload);
}

TEST_CASE("hosts/client LiveHotReloadWatcher debounces edits and excludes sibling files") {
    fixtures::TemporaryDirectory tmp;
    using Kind = client::HotReloadDispatch::Kind;
    const auto shader_dir = tmp.Path() / "shaders";
    const auto bin_dir = tmp.Path() / "bin";
    const auto game_so = bin_dir / "game.so";
    const auto unrelated = bin_dir / "notes.txt";
    fixtures::WriteTextFile(shader_dir / "s.slang", "// v1");
    fixtures::WriteTextFile(game_so, "so-v1");
    fixtures::WriteTextFile(unrelated, "u1");
    {
        client::LiveHotReloadWatcher w;
        REQUIRE((w.Watch(shader_dir.string(), Kind::Shader, 15u) && w.Watch(game_so.string(), Kind::Game, 15u)));
        fixtures::WriteTextFile(shader_dir / "s.slang", "// v2");
        fixtures::WriteTextFile(game_so, "so-v2");
        CHECK_FALSE(w.PollEvents().Any());
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        const auto ev = w.PollEvents();
        CHECK((ev.shaders && ev.game));
        w.Stop();
    }
    {
        client::LiveHotReloadWatcher w;
        REQUIRE(w.Watch(game_so.string(), Kind::Game, 0u));
        fixtures::WriteTextFile(unrelated, "u2");
        CHECK_FALSE(w.PollEvents().Any());
        const auto pack = tmp.Path() / "patch.zip";
        fixtures::WriteTextFile(pack, "old");
        REQUIRE(w.Watch(pack.string(), Kind::Archive, 0u));
        fixtures::WriteTextFile(tmp.Path() / "next.zip", "new");
        CHECK_FALSE(w.PollEvents().Any());
        fixtures::WriteTextFile(pack, "updated");
        CHECK(w.PollEvents().content);
        REQUIRE(w.Watch(tmp.Path().string(), Kind::Source, 0u));
        fixtures::WriteTextFile(tmp.Path() / "notes.md", "notes");
        CHECK_FALSE(w.PollEvents().Any());
        fixtures::WriteTextFile(tmp.Path() / "game.cpp", "v2");
        CHECK(w.PollEvents().build);
        const auto ui = tmp.Path() / "ui";
        std::filesystem::create_directories(ui);
        REQUIRE(w.Watch(ui.string(), Kind::Content, 0u));
        for (const auto* name : {"menu.rml", "menu.rcss", "init.luau", "manifest.toml"}) {
            fixtures::WriteTextFile(ui / name, "edit");
            const auto update = w.PollEvents();
            const bool document = core::StrView{name}.ends_with(".rml") || core::StrView{name}.ends_with(".rcss");
            CHECK((update.documents == document && update.content != document));
            CHECK_FALSE((update.shaders || update.game || update.build));
        }
        w.Stop();
        CHECK_FALSE(w.Active());
    }
}

TEST_CASE("hosts/client resimulation suppresses sounds and notifications") {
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
    core::u32 tick_counter = 0u;
    core::u32 cast_calls = 0u;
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
    cb.step_client = [&](const client::Command& c) { tick_counter += c.frames; };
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

TEST_CASE("hosts/client save_export and save_import support slot, card, multi-card bundle, QR chunks, and backup") {
    fixtures::TemporaryDirectory src_profile;
    fixtures::TemporaryDirectory dst_profile;
    sim::SimRuntime src_rt;
    sim::SimRuntime dst_rt;
    sim::GameHost src_host{src_rt};
    sim::GameHost dst_host{dst_rt};
    static const contract::GameModuleContract save_module = [] {
        contract::GameModuleContract api{};
        api.abi_version = contract::kContractABIVersion;
        api.struct_size = sizeof(api);
        api.game_id = "share4.test";
        api.state_schema_version = 1u;
        api.on_load = [](const contract::HostServiceTable*, bool) { return true; };
        return api;
    }();
    auto src_cards = hosts::ProfileCards::Bind(src_host, src_profile.Path().string(), "", "");
    auto dst_cards = hosts::ProfileCards::Bind(dst_host, dst_profile.Path().string(), "", "");
    REQUIRE((src_host.LoadStatic([] { return &save_module; }) && dst_host.LoadStatic([] { return &save_module; })));

    auto make_card = [](core::u32 slot_1based, core::u32 seed) {
        std::vector<core::byte> card(core::kMemoryCardBytes);
        core::FormatBlankMemoryCard(card);
        std::vector<core::byte> slot_data(core::kMemoryCardSlotBytes, core::byte{0u});
        core::StoreLe<core::u32>(slot_data.data(), 0x51u);
        core::StoreLe<core::u32>(slot_data.data() + 4u, static_cast<core::u32>(core::kMemoryCardBlockBytes));
        core::StoreLe<core::u16>(slot_data.data() + 8u, 0xFFFFu);
        std::memcpy(slot_data.data() + 10u, "SLOT_TEST", 9u);
        core::u8 sum = 0u;
        for (core::usize i = 0u; i < core::kMemoryCardFrameBytes - 1u; ++i) {
            sum = static_cast<core::u8>(sum ^ std::to_integer<core::u8>(slot_data[i]));
        }
        slot_data[core::kMemoryCardFrameBytes - 1u] = core::byte{sum};
        core::u32 lcg = seed;
        for (core::usize i = 0u; i < 4096u; ++i) {
            lcg = lcg * 1664525u + 1013904223u;
            slot_data[core::kMemoryCardFrameBytes + i] = static_cast<core::byte>((lcg >> 24u) & 0xFFu);
        }
        REQUIRE(core::InsertMemoryCardSlot(card, slot_data, slot_1based).has_value());
        return card;
    };

    const auto card1 = make_card(3u, 0x11223344u);
    const auto card2 = make_card(4u, 0x55667788u);
    REQUIRE((src_cards->Write(0u, card1) && src_cards->Write(1u, card2)));

    // 1. Single slot export -> import into dst Card 1 auto-picks Slot 1.
    const auto slot_exp = client::HandleSaveExportDevCommand(src_host, src_cards.get(), src_profile.Path().string(),
                                                             "slot 3", nullptr, nullptr);
    REQUIRE(slot_exp.ok);
    const auto slot_json = core::json::ParseText(slot_exp.data_json);
    REQUIRE((slot_json && slot_json->find("share_string") != nullptr));
    const core::Str slot_str{*slot_json->find("share_string")->AsString()};
    const auto slot_imp =
        client::HandleSaveImportDevCommand(dst_host, dst_cards.get(), dst_profile.Path().string(), slot_str);
    REQUIRE(slot_imp.ok);

    // 2. Corrupt import leaves existing dst card1 untouched.
    std::vector<core::byte> before_corrupt(core::kMemoryCardBytes);
    bool present = false;
    REQUIRE((dst_cards->Read(0u, before_corrupt, present) && present));
    const auto bad_imp = client::HandleSaveImportDevCommand(dst_host, dst_cards.get(), dst_profile.Path().string(),
                                                            "SHARE4S1:corruptpayload");
    CHECK_FALSE(bad_imp.ok);
    std::vector<core::byte> after_corrupt(core::kMemoryCardBytes);
    REQUIRE((dst_cards->Read(0u, after_corrupt, present) && present));
    CHECK(after_corrupt == before_corrupt);

    // 3. Full card import creates atomic .bak backup of previous card1.mcr.
    const auto card_exp = client::HandleSaveExportDevCommand(src_host, src_cards.get(), src_profile.Path().string(),
                                                             "card 1", nullptr, nullptr);
    REQUIRE(card_exp.ok);
    const auto card_json = core::json::ParseText(card_exp.data_json);
    const core::Str card_str{*card_json->find("share_string")->AsString()};
    const auto card_imp =
        client::HandleSaveImportDevCommand(dst_host, dst_cards.get(), dst_profile.Path().string(), card_str);
    REQUIRE(card_imp.ok);
    CHECK(std::filesystem::exists(dst_profile.Path() / "saves/card1.mcr.bak"));

    // 4. Multi-card bundle (Card 1 + Card 2) paged QR chunk export + out-of-order chunk import.
    const auto bundle_exp = client::ExecuteSaveShareExport(
        src_host, src_cards.get(), src_profile.Path().string(),
        client::ui::SaveShareRequest{.scope = client::ui::SaveShareScope::AllMemoryCards});
    REQUIRE((bundle_exp && bundle_exp->qr_pages.size() >= 2u));

    core::SaveShareQrAssembler assembler;
    for (core::usize rev = bundle_exp->qr_pages.size(); rev > 1u; --rev) {
        const auto chunk_imp = client::HandleSaveImportDevCommand(
            dst_host, dst_cards.get(), dst_profile.Path().string(), bundle_exp->qr_pages[rev - 1u], &assembler);
        REQUIRE(chunk_imp.ok);
    }
    const auto final_imp = client::HandleSaveImportDevCommand(dst_host, dst_cards.get(), dst_profile.Path().string(),
                                                              bundle_exp->qr_pages.front(), &assembler);
    REQUIRE(final_imp.ok);

    std::vector<core::byte> imported1(core::kMemoryCardBytes);
    std::vector<core::byte> imported2(core::kMemoryCardBytes);
    bool p1 = false;
    bool p2 = false;
    REQUIRE((dst_cards->Read(0u, imported1, p1) && dst_cards->Read(1u, imported2, p2) && p1 && p2));
    CHECK(imported1 == card1);
    CHECK(imported2 == card2);
}
