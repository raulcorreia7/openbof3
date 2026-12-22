#include <engine/base/strings.hpp>
#include <engine/client/audio.hpp>
#include <engine/sim/world.hpp>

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

void bench_audio_simd() {
    std::cout << "\n=== 4. Interleaved stereo mixing ===\n";
    constexpr usize kL1Frames = 512; // 10.6ms @ 48kHz stereo (L1-resident 4 KiB/buffer)
    constexpr usize kFrames = 16384; // 341ms @ 48kHz stereo
    std::vector<f32> src(kFrames * 2u, 0.25f);
    std::vector<f32> dst(kFrames * 2u, 0.10f);

    std::cout << "\n[audio_simd] mixer = " << audio::audio_simd_target_name() << "\n";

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
        audio::mix_add_stereo_simd(dst.data(), src.data(), kL1Frames, 0.65f, 0.35f);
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
        audio::mix_add_stereo_simd(dst.data(), src.data(), kFrames, 0.65f, 0.35f);
        nb::doNotOptimizeAway(dst.data());
    });
}

void bench_audio_engine_reverb() {
    std::cout << "\n=== 4b. AudioEngine::render_audio_frames (stereo comb reverb + active voices) ===\n";
    constexpr u32 kSampleRate = 48000u;
    constexpr u32 kVoiceCount = 8u;
    constexpr u32 kClipFrames = 4096u;

    audio::AudioClip clip{};
    clip.sample_rate = kSampleRate;
    clip.channels = 2u;
    clip.pcm_interleaved.resize(static_cast<usize>(kClipFrames) * 2u);
    for (u32 f = 0; f < kClipFrames; ++f) {
        const f32 t = static_cast<f32>(f);
        clip.pcm_interleaved[static_cast<usize>(f) * 2u] = std::sin(t * 0.05f) * 0.25f;
        clip.pcm_interleaved[static_cast<usize>(f) * 2u + 1u] = std::cos(t * 0.07f) * 0.25f;
    }

    auto make_engine = [&](bool reverb_on) {
        auto eng = std::make_unique<audio::AudioEngine>(kSampleRate, 2u, 64u, 1024u);
        eng->set_reverb_enabled(reverb_on);
        for (u32 i = 0; i < kVoiceCount; ++i) {
            const f32 pan_x = static_cast<f32>(i) - 3.5f;
            (void)eng->play_voice(&clip, Vec3{pan_x, 0.0f, 1.0f}, 0.5f, true);
        }
        return eng;
    };

    auto dry_eng = make_engine(false);
    auto wet_eng = make_engine(true);
    std::vector<f32> out(512u * 2u, 0.0f);

    // Warm up reverb wet ramp so steady-state benchmarks measure sustained comb processing.
    for (int i = 0; i < 4; ++i) {
        wet_eng->render_audio_frames(out.data(), 512u, 2u);
        dry_eng->render_audio_frames(out.data(), 512u, 2u);
    }

    nb::Bench b;
    b.title("AudioEngine 8 Stereo Voices").unit("block").warmup(50).minEpochIterations(500);

    b.run("render_audio_frames 256 (dry)", [&] {
        dry_eng->render_audio_frames(out.data(), 256u, 2u);
        nb::doNotOptimizeAway(out.data());
    });
    b.run("render_audio_frames 256 (reverb)", [&] {
        wet_eng->render_audio_frames(out.data(), 256u, 2u);
        nb::doNotOptimizeAway(out.data());
    });
    b.run("render_audio_frames 512 (reverb)", [&] {
        wet_eng->render_audio_frames(out.data(), 512u, 2u);
        nb::doNotOptimizeAway(out.data());
    });

    std::cout << "AudioEngine xruns: dry=" << dry_eng->xrun_count() << ", reverb=" << wet_eng->xrun_count()
              << ", rendered_frames_reverb=" << wet_eng->rendered_frames() << "\n";
}

void bench_sim_world_tick() {
    using namespace core::literals;
    std::cout << "\n=== 4c. SimWorld::tick Hot Path (256 entities, Transform + PrevTransform + WorldTransform) ===\n";
    constexpr u32 kEntities = 256u;
    sim::SimWorld world;
    auto& reg = world.registry();
    for (u32 i = 0; i < kEntities; ++i) {
        const auto e = reg.create();
        const Vec3 pos{static_cast<f32>(i), 1.0f, 2.0f};
        reg.emplace<sim::Transform>(e, sim::Transform{pos});
        reg.emplace<sim::PrevTransform>(e, sim::PrevTransform{pos});
        reg.emplace<sim::WorldTransform>(e);
        reg.emplace<sim::Name>(e, sim::Name{StrID{"ent_" + std::to_string(i)}});
    }

    world.scheduler().register_system(sim::SimPhase::Sim, "integrate_pos"_id, [](entt::registry& r, f64 dt) {
        const f32 step = static_cast<f32>(dt);
        auto view = r.view<sim::Transform, sim::PrevTransform>();
        for (const entt::entity e : view) {
            auto& tr = view.get<sim::Transform>(e);
            auto& prev = view.get<sim::PrevTransform>(e);
            prev.position = tr.position;
            tr.position.x += step;
        }
    });

    nb::Bench b;
    b.title("SimWorld::tick (256 Active Entities)").unit("tick").warmup(100).minEpochIterations(2000);
    b.run("SimWorld::tick 256 entities (Transform+PrevTransform)", [&] {
        world.tick(1.0 / 60.0);
        nb::doNotOptimizeAway(reg.storage<sim::Transform>().size());
    });
}
