#include <engine/client/audio/audio.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#if defined(ENGINE_BENCH_HAS_SPU)
  #include <bof3/render/audio/spu_synth.hpp>
#endif

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#include <nanobench.h>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace core;
namespace nb = ankerl::nanobench;

} // namespace

void BenchAudioSimd() {
    std::cout << "\n=== 4. Interleaved stereo mixing ===\n";
    constexpr usize kL1Frames = 512; // 10.6ms @ 48kHz stereo (L1-resident 4 KiB/buffer)
    constexpr usize kFrames = 16384; // 341ms @ 48kHz stereo
    std::vector<f32> src(kFrames * 2u, 0.25f);
    std::vector<f32> dst(kFrames * 2u, 0.10f);

    std::cout << "\n[audio_simd] mixer = " << client::AudioSimdTargetName() << "\n";

    nb::Bench l1_bench;
    l1_bench.title("512 Stereo Frames Mix-Add (L1 Working Set)").unit("batch").warmup(100).minEpochIterations(2000);

    l1_bench.run("inline stereo mix-add (512 frames)", [&] {
        for (usize i = 0; i < kL1Frames * 2u; i += 2) {
            dst[i] += src[i] * 0.65f;
            dst[i + 1] += src[i + 1] * 0.35f;
        }
        nb::doNotOptimizeAway(dst.data());
    });

    l1_bench.run("client stereo mix-add (512 frames)", [&] {
        client::MixAddStereoSimd(dst.data(), src.data(), kL1Frames, 0.65f, 0.35f);
        nb::doNotOptimizeAway(dst.data());
    });

    nb::Bench bench;
    bench.title("16k Stereo Frames Mix-Add").unit("batch").warmup(50).minEpochIterations(200);

    bench.run("inline stereo mix-add (16k frames)", [&] {
        for (usize i = 0; i < kFrames * 2u; i += 2) {
            dst[i] += src[i] * 0.65f;
            dst[i + 1] += src[i + 1] * 0.35f;
        }
        nb::doNotOptimizeAway(dst.data());
    });

    bench.run("client stereo mix-add (16k frames)", [&] {
        client::MixAddStereoSimd(dst.data(), src.data(), kFrames, 0.65f, 0.35f);
        nb::doNotOptimizeAway(dst.data());
    });
}

void BenchAudioEngineReverb() {
    std::cout << "\n=== 4b. SoundWorld::render_audio_frames (stereo comb reverb + active voices) ===\n";
    constexpr u32 kSampleRate = 48000u;
    constexpr u32 kVoiceCount = 8u;
    constexpr u32 kClipFrames = 4096u;

    core::AudioClip clip{};
    clip.sample_rate = kSampleRate;
    clip.channels = 2u;
    clip.pcm_interleaved.resize(static_cast<usize>(kClipFrames) * 2u);
    for (u32 f = 0; f < kClipFrames; ++f) {
        const f32 t = static_cast<f32>(f);
        clip.pcm_interleaved[static_cast<usize>(f) * 2u] = std::sin(t * 0.05f) * 0.25f;
        clip.pcm_interleaved[static_cast<usize>(f) * 2u + 1u] = std::cos(t * 0.07f) * 0.25f;
    }

    auto make_engine = [&](bool reverb_on) {
        auto eng = std::make_unique<client::SoundWorld>(kSampleRate, 2u, 64u, 1024u);
        eng->SetReverbEnabled(reverb_on);
        for (u32 i = 0; i < kVoiceCount; ++i) {
            const f32 pan_x = static_cast<f32>(i) - 3.5f;
            (void)eng->PlayVoice(&clip, Vec3{pan_x, 0.0f, 1.0f}, 0.5f, true);
        }
        return eng;
    };

    auto dry_eng = make_engine(false);
    auto wet_eng = make_engine(true);
    std::vector<f32> out(512u * 2u, 0.0f);

    // Warm up reverb wet ramp so steady-state benchmarks measure sustained comb processing.
    for (int i = 0; i < 4; ++i) {
        wet_eng->RenderAudioFrames(out.data(), 512u, 2u);
        dry_eng->RenderAudioFrames(out.data(), 512u, 2u);
    }

    nb::Bench b;
    b.title("SoundWorld 8 Stereo Voices").unit("block").warmup(50).minEpochIterations(500);

    b.run("render_audio_frames 256 (dry)", [&] {
        dry_eng->RenderAudioFrames(out.data(), 256u, 2u);
        nb::doNotOptimizeAway(out.data());
    });
    b.run("render_audio_frames 256 (reverb)", [&] {
        wet_eng->RenderAudioFrames(out.data(), 256u, 2u);
        nb::doNotOptimizeAway(out.data());
    });
    b.run("render_audio_frames 512 (reverb)", [&] {
        wet_eng->RenderAudioFrames(out.data(), 512u, 2u);
        nb::doNotOptimizeAway(out.data());
    });

    std::cout << "SoundWorld xruns: dry=" << dry_eng->XrunCount() << ", reverb=" << wet_eng->XrunCount()
              << ", rendered_frames_reverb=" << wet_eng->RenderedFrames() << "\n";
}

void BenchSpuSynth() {
#if defined(ENGINE_BENCH_HAS_SPU)
    std::cout << "\n=== 4d. Accurate PS1 SPUSynth (24 voices, ADPCM+Gauss+ADSR, HW Reverb, StudioHd, Resample) ===\n";
    using namespace bof3::audio;

    // Build a deterministic looping 16-block ADPCM waveform in SPU RAM.
    std::vector<byte> adpcm(64u * kAdpcmBlockBytes, byte{0});
    for (usize blk = 0u; blk < 64u; ++blk) {
        const usize off = blk * kAdpcmBlockBytes;
        const u8 filter = static_cast<u8>((blk % 4u) + 1u);
        const u8 shift = static_cast<u8>(2u + (blk % 5u));
        adpcm[off] = static_cast<byte>((filter << 4u) | shift);
        adpcm[off + 1u] = static_cast<byte>(blk == 0u ? 0x04u : (blk == 63u ? 0x03u : 0x00u));
        for (usize j = 2u; j < kAdpcmBlockBytes; ++j) {
            adpcm[off + j] = static_cast<byte>((blk * 29u + j * 17u) & 0xFFu);
        }
    }

    auto make_spu = [&](ReverbQuality quality) {
        auto spu = std::make_unique<SPUSynth>();
        spu->UploadRam(0x1000u, adpcm);
        spu->SetReverbPreset(ReverbPreset::Hall);
        spu->SetReverbQuality(quality);
        spu->SetReverbMasterEnable(true);
        spu->SetMainVolume(0x3FFF, 0x3FFF);
        spu->SetReverbVolume(0x2000, 0x2000);
        spu->SetEonMask(0x00FFFFFFu);
        for (u32 v = 0u; v < kSpuVoiceCount; ++v) {
            VoiceParams vp{};
            vp.start_addr = 0x1000u;
            vp.loop_addr = 0x1000u;
            vp.pitch = static_cast<u16>(0x0A00u + v * 0x00A0u);
            vp.vol_left = static_cast<i16>(0x2400 + (v & 3u) * 0x0300);
            vp.vol_right = static_cast<i16>(0x2400 + ((v + 2u) & 3u) * 0x0300);
            vp.adsr1 = 0x80FFu;
            vp.adsr2 = 0x000Fu;
            spu->KeyOn(v, vp);
        }
        return spu;
    };

    auto spu_hw = make_spu(ReverbQuality::Hardware);
    auto spu_hd = make_spu(ReverbQuality::StudioHd);
    std::vector<i16> pcm_i16(512u * 2u, 0);
    std::vector<f32> pcm_f32(512u * 2u, 0.0f);

    // Warm up reverb state.
    for (u32 i = 0u; i < 8u; ++i) {
        spu_hw->RenderStereoI16(pcm_i16.data(), 512u);
        spu_hd->RenderStereoI16(pcm_i16.data(), 512u);
    }

    nb::Bench b;
    b.title("SPUSynth 24 Voices (512 frames)").unit("block").warmup(30).minEpochIterations(200);

    b.run("SPUSynth 24v HW Reverb RenderStereoI16 (512f)", [&] {
        spu_hw->RenderStereoI16(pcm_i16.data(), 512u);
        nb::doNotOptimizeAway(pcm_i16.data());
    });
    b.run("SPUSynth 24v StudioHd RenderStereoI16 (512f)", [&] {
        spu_hd->RenderStereoI16(pcm_i16.data(), 512u);
        nb::doNotOptimizeAway(pcm_i16.data());
    });
    b.run("SPUSynth 24v HW Reverb RenderStereoF32 (512f)", [&] {
        spu_hw->RenderStereoF32(pcm_f32.data(), 512u);
        nb::doNotOptimizeAway(pcm_f32.data());
    });
    const AudioSynthNode node = spu_hw->AsSynthNode();
    b.run("SPUSynth 24v 44.1->48kHz Resample Callback (512f)", [&] {
        node.render_fn(node.userdata, pcm_f32.data(), 512u, 2u, 48000u);
        nb::doNotOptimizeAway(pcm_f32.data());
    });
#endif
}

void BenchSimRuntimeTick() {
    using namespace core::literals;
    std::cout << "\n=== 4c. SimRuntime::Tick Hot Path (256 SlotMap actors) ===\n";
    constexpr u32 kActors = 256u;
    struct ActorPose {
        Vec3 position{0.0f};
        Vec3 prev_position{0.0f};
    };
    struct ActorTag {};
    core::memory::SlotMap<ActorPose, ActorTag> actors;
    for (u32 i = 0; i < kActors; ++i) {
        const Vec3 pos{static_cast<f32>(i), 1.0f, 2.0f};
        (void)actors.Emplace(ActorPose{pos, pos});
    }

    sim::SimRuntime runtime;
    runtime.Scheduler().RegisterSystem(sim::SimPhase::Sim, "integrate_pos"_id, [&actors](f64 dt) {
        const f32 step = static_cast<f32>(dt);
        for (ActorPose& a : actors.Values()) {
            a.prev_position = a.position;
            a.position.x += step;
        }
    });

    nb::Bench b;
    b.title("SimRuntime::Tick (256 SlotMap Actors)").unit("tick").warmup(100).minEpochIterations(2000);
    b.run("SimRuntime::Tick 256 SlotMap actors", [&] {
        runtime.Tick(1.0 / 60.0);
        nb::doNotOptimizeAway(actors.Size());
    });

    // 4e. Luau system tick, wrapped system chain, StrID event dispatch, and generational host-fn hotpath.
    std::cout << "\n=== 4e. Luau Hotpath (System Tick, Wrap Chain, Event Dispatch, HostFn) ===\n";
    sim::SimRuntime luau_world;
    f64 host_sink = 0.0;
    luau_world.Scheduler().RegisterSystem(sim::SimPhase::Sim, "native_step"_id, [&](f64 dt) { host_sink += dt; });

    sim::LuauHost luau{luau_world};
    luau.RegisterHostFunction(
        "bench", "accum",
        [&](StrView, Span<const sim::LuauScalar> args) -> Expected<std::vector<sim::LuauScalar>, Str> {
            if (!args.empty()) {
                if (const auto* n = std::get_if<f64>(args.data())) host_sink += *n;
            }
            return std::vector<sim::LuauScalar>{host_sink};
        });
    (void)luau.EvalModChunk("bench_mod", "control.luau", R"luau(
        local acc = 0
        systems.register("Sim", "luau_step", function(dt)
            acc = acc + dt
            bench.accum(dt)
        end, 10)
        systems.wrap("native_step", function(dt, next_fn)
            next_fn(dt)
        end)
        events.subscribe("bench_ev", function(ev)
            acc = acc + ev.delta
        end)
    )luau");
    (void)luau.EvalModChunk("bench_mod2", "control.luau", R"luau(
        systems.wrap("native_step", function(dt, next_fn)
            next_fn(dt)
        end)
    )luau");

    const std::pair<StrView, sim::LuauScalar> ev_fields[]{{"delta", 1.0}};
    nb::Bench lb;
    lb.title("Luau System/Wrap/Event Hotpath").unit("op").warmup(50).minEpochIterations(1000);
    lb.run("Luau SimRuntime::Tick (sys + 2x wrap + host_fn)", [&] {
        luau_world.Tick(1.0 / 60.0);
        nb::doNotOptimizeAway(host_sink);
    });
    lb.run("Luau DispatchEvent StrID (structured)", [&] {
        luau.DispatchEvent("bench_ev"_id, ev_fields);
        nb::doNotOptimizeAway(host_sink);
    });
}

void BenchRngModBagEventAndHostAbi() {
    using namespace core::literals;
    std::cout << "\n=== 4f. RNGHub, ModBag, EventQueue, and GameHost C-ABI Hotpath ===\n";

    core::RNGHub rng{0x123456789ABCDEF0ULL};
    core::memory::ModBag bag;
    bag.SetInt("mod.alpha", "hp_bonus", 42);
    bag.SetInt("mod.alpha", "ap_bonus", 15);
    bag.SetInt("mod.beta", "speed_pct", 110);

    struct BenchEvent {
        u64 value = 0u;
    };
    sim::SimRuntime host_rt;
    sim::GameHost host{host_rt, nullptr, nullptr, nullptr, &rng};
    const auto& svc = host.Services();
    u64 ev_sum = 0u;
    (void)host_rt.Events().Subscribe<BenchEvent>([&](const BenchEvent& ev) { ev_sum += ev.value; });

    nb::Bench b;
    b.title("Core/Sim Zero-Cost Primitives").unit("op").warmup(100).minEpochIterations(5000);
    b.run("RNGHub::Battle().NextU64()", [&] { nb::doNotOptimizeAway(rng.Battle().NextU64()); });
    b.run("ModBag::Find (hit)", [&] { nb::doNotOptimizeAway(bag.Find("mod.alpha", "hp_bonus")); });
    b.run("EventQueue Enqueue+Flush (1 ev)", [&] {
        host_rt.Events().Enqueue(BenchEvent{1u});
        host_rt.Events().Flush();
        nb::doNotOptimizeAway(ev_sum);
    });
    b.run("GameHost C-ABI CbRngNextU64", [&] { nb::doNotOptimizeAway(svc.rng_next_u64(svc.host, 0u)); });
    b.run("GameHost C-ABI CbFrameIndex", [&] { nb::doNotOptimizeAway(svc.frame_index(svc.host)); });
}
