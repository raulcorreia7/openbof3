#include <engine/client/audio.hpp>
#include <engine/client/interpolation.hpp>
#include <engine/client/ui.hpp>
#include <engine/core/arena.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/lru_cache.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/tlsf_pool.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>
#include <foundation/base/hash.hpp>

#include <algorithm>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#define ANKERL_NANOBENCH_IMPLEMENT
#include <ankerl/unordered_dense.h>
#include <mimalloc.h>
#include <nanobench.h>

#if defined(OPENBOF3_HAS_HWY)
  #include <hwy/highway.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

void bench_arena(ankerl::nanobench::Bench& bench);
void bench_ecs(ankerl::nanobench::Bench& bench);
void bench_dispatch(ankerl::nanobench::Bench& bench);
void bench_script_fields(ankerl::nanobench::Bench& bench);

namespace {

using namespace engine::core;
namespace nb = ankerl::nanobench;

usize current_rss_kib() {
    std::ifstream f("/proc/self/status");
    std::string line;
    while (std::getline(f, line)) {
        if (line.starts_with("VmRSS:")) {
            return static_cast<usize>(std::strtoull(line.c_str() + 6, nullptr, 10));
        }
    }
    return 0;
}

template <class AllocFn, class FreeFn> f64 measure_p99_ns(AllocFn&& alloc_fn, FreeFn&& free_fn, usize iters) {
    std::vector<f64> samples;
    samples.reserve(iters);
    for (usize i = 0; i < iters; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        void* p = alloc_fn(64 + (i % 8) * 64);
        free_fn(p);
        const auto t1 = std::chrono::steady_clock::now();
        samples.push_back(std::chrono::duration<f64, std::nano>(t1 - t0).count());
    }
    std::ranges::sort(samples);
    return samples[(samples.size() * 99) / 100];
}

void bench_allocators() {
    std::cout << "\n=== 1. Allocator Benchmarks (1-thread, 4-thread, p99, RSS purge) ===\n";

    nb::Bench b;
    b.title("Alloc+Free 64B-512B (1-thread)").unit("op").warmup(1000).minEpochIterations(50000);

    usize idx = 0;
    b.run("system malloc/free", [&] {
        void* p = std::malloc(64 + (idx++ & 7u) * 64);
        nb::doNotOptimizeAway(p);
        std::free(p);
    });

    idx = 0;
    b.run("mimalloc mi_malloc/mi_free", [&] {
        void* p = mi_malloc(64 + (idx++ & 7u) * 64);
        nb::doNotOptimizeAway(p);
        mi_free(p);
    });

    TlsfPool tlsf{usize{4} * 1024 * 1024};
    idx = 0;
    b.run("TlsfPool O(1) alloc/free", [&] {
        void* p = tlsf.alloc(64 + (idx++ & 7u) * 64);
        nb::doNotOptimizeAway(p);
        tlsf.free(p);
    });

    // 4-thread scaling
    auto run_mt = [](auto alloc_fn, auto free_fn) -> f64 {
        constexpr usize kThreads = 4;
        constexpr usize kOps = 100'000;
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<std::thread> ts;
        ts.reserve(kThreads);
        for (usize t = 0; t < kThreads; ++t) {
            ts.emplace_back([&] {
                for (usize i = 0; i < kOps; ++i) {
                    void* p = alloc_fn(64 + (i & 7u) * 64);
                    nb::doNotOptimizeAway(p);
                    free_fn(p);
                }
            });
        }
        for (auto& th : ts) th.join();
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<f64, std::milli>(t1 - t0).count();
    };

    const f64 mt_sys = run_mt([](usize s) { return std::malloc(s); }, [](void* p) { std::free(p); });
    const f64 mt_mi = run_mt([](usize s) { return mi_malloc(s); }, [](void* p) { mi_free(p); });

    const f64 p99_sys = measure_p99_ns([](usize s) { return std::malloc(s); }, [](void* p) { std::free(p); }, 20000);
    const f64 p99_mi = measure_p99_ns([](usize s) { return mi_malloc(s); }, [](void* p) { mi_free(p); }, 20000);
    const f64 p99_tlsf = measure_p99_ns([&](usize s) { return tlsf.alloc(s); }, [&](void* p) { tlsf.free(p); }, 20000);

    // RSS before/after purge on 32 MiB burst
    std::vector<void*> burst;
    burst.reserve(8192);
    for (usize i = 0; i < 8192; ++i) {
        void* p = mi_malloc(4096);
        std::memset(p, 1, 4096);
        burst.push_back(p);
    }
    const usize rss_peak = current_rss_kib();
    for (void* p : burst) mi_free(p);
    mi_collect(true);
    const usize rss_after_mi = current_rss_kib();

    std::cout << "4-thread (400k ops): system=" << mt_sys << "ms, mimalloc=" << mt_mi << "ms\n";
    std::cout << "p99 latency (ns): system=" << p99_sys << ", mimalloc=" << p99_mi << ", TlsfPool=" << p99_tlsf << "\n";
    std::cout << "mimalloc 32MiB burst RSS (KiB): peak=" << rss_peak << ", after_mi_collect=" << rss_after_mi << "\n";
}

void bench_hash_maps() {
    std::cout << "\n=== 2. Hash Map Benchmarks (ankerl::unordered_dense vs std::unordered_map) ===\n";
    constexpr usize kKeys = 10'000;
    std::vector<StrId> keys;
    keys.reserve(kKeys);
    std::unordered_map<StrId, u32> std_map;
    ankerl::unordered_dense::map<StrId, u32> dense_map;
    std_map.reserve(kKeys);
    dense_map.reserve(kKeys);

    for (usize i = 0; i < kKeys; ++i) {
        const Str s = "asset_key_benchmark_" + std::to_string(i);
        const StrId id{s};
        keys.push_back(id);
        std_map.emplace(id, static_cast<u32>(i));
        dense_map.emplace(id, static_cast<u32>(i));
    }

    nb::Bench b;
    b.title("10k StrId Lookups").unit("batch").warmup(50).minEpochIterations(200);

    b.run("std::unordered_map<StrId, u32>", [&] {
        u64 acc = 0;
        for (const StrId k : keys) {
            const auto it = std_map.find(k);
            if (it != std_map.end()) acc += it->second;
        }
        nb::doNotOptimizeAway(acc);
    });

    b.run("ankerl::unordered_dense::map<StrId, u32>", [&] {
        u64 acc = 0;
        for (const StrId k : keys) {
            const auto it = dense_map.find(k);
            if (it != dense_map.end()) acc += it->second;
        }
        nb::doNotOptimizeAway(acc);
    });
}

void bench_simd() {
    std::cout << "\n=== 3. SIMD Benchmarks (Google Highway vs Scalar float32 lerp) ===\n";
    constexpr usize kCount = 65536;
    std::vector<f32> a(kCount, 1.25f);
    std::vector<f32> b_vec(kCount, 9.75f);
    std::vector<f32> out(kCount, 0.0f);
    const f32 alpha = 0.35f;

    nb::Bench bench;
    bench.title("64k float32 Transform Lerp").unit("batch").warmup(50).minEpochIterations(200);

    bench.run("scalar lerp (64k floats)", [&] {
        for (usize i = 0; i < kCount; ++i) {
            out[i] = a[i] + (b_vec[i] - a[i]) * alpha;
        }
        nb::doNotOptimizeAway(out.data());
    });

#if defined(OPENBOF3_HAS_HWY)
    namespace hn = hwy::HWY_NAMESPACE;
    bench.run("Google Highway SIMD lerp (64k floats)", [&] {
        const hn::ScalableTag<f32> d;
        const usize lanes = hn::Lanes(d);
        const auto v_alpha = hn::Set(d, alpha);
        usize i = 0;
        for (; i + lanes <= kCount; i += lanes) {
            const auto va = hn::LoadU(d, a.data() + i);
            const auto vb = hn::LoadU(d, b_vec.data() + i);
            const auto vr = hn::MulAdd(hn::Sub(vb, va), v_alpha, va);
            hn::StoreU(vr, d, out.data() + i);
        }
        for (; i < kCount; ++i) {
            out[i] = a[i] + (b_vec[i] - a[i]) * alpha;
        }
        nb::doNotOptimizeAway(out.data());
    });
#endif
}

void bench_audio_simd() {
    std::cout << "\n=== 4. Interleaved stereo mixing ===\n";
    constexpr usize kL1Frames = 512; // 10.6ms @ 48kHz stereo (L1-resident 4 KiB/buffer)
    constexpr usize kFrames = 16384; // 341ms @ 48kHz stereo
    std::vector<f32> src(kFrames * 2u, 0.25f);
    std::vector<f32> dst(kFrames * 2u, 0.10f);

    std::cout << "\n[audio_simd] mixer = " << engine::client::audio_simd_target_name() << "\n";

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
        engine::client::mix_add_stereo_simd(dst.data(), src.data(), kL1Frames, 0.65f, 0.35f);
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
        engine::client::mix_add_stereo_simd(dst.data(), src.data(), kFrames, 0.65f, 0.35f);
        nb::doNotOptimizeAway(dst.data());
    });
}

void bench_audio_engine_reverb() {
    std::cout << "\n=== 4b. AudioEngine::render_audio_frames (stereo comb reverb + active voices) ===\n";
    constexpr u32 kSampleRate = 48000u;
    constexpr u32 kVoiceCount = 8u;
    constexpr u32 kClipFrames = 4096u;

    engine::audio::AudioClip clip{};
    clip.sample_rate = kSampleRate;
    clip.channels = 2u;
    clip.pcm_interleaved.resize(static_cast<usize>(kClipFrames) * 2u);
    for (u32 f = 0; f < kClipFrames; ++f) {
        const f32 t = static_cast<f32>(f);
        clip.pcm_interleaved[static_cast<usize>(f) * 2u] = std::sin(t * 0.05f) * 0.25f;
        clip.pcm_interleaved[static_cast<usize>(f) * 2u + 1u] = std::cos(t * 0.07f) * 0.25f;
    }

    auto make_engine = [&](bool reverb_on) {
        auto eng = std::make_unique<engine::audio::AudioEngine>(kSampleRate, 2u, 64u, 1024u);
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
    using namespace engine::core::literals;
    std::cout << "\n=== 4c. SimWorld::tick Hot Path (256 entities, Transform + PrevTransform + WorldTransform) ===\n";
    constexpr u32 kEntities = 256u;
    engine::sim::SimWorld world;
    auto& reg = world.registry();
    for (u32 i = 0; i < kEntities; ++i) {
        const auto e = reg.create();
        const Vec3 pos{static_cast<f32>(i), 1.0f, 2.0f};
        reg.emplace<engine::sim::Transform>(e, engine::sim::Transform{pos});
        reg.emplace<engine::sim::PrevTransform>(e, engine::sim::PrevTransform{pos});
        reg.emplace<engine::sim::WorldTransform>(e);
        reg.emplace<engine::sim::Name>(e, engine::sim::Name{StrId{"ent_" + std::to_string(i)}});
    }

    world.scheduler().register_system(engine::sim::SimPhase::Sim, "integrate_pos"_id, [](entt::registry& r, f64 dt) {
        const f32 step = static_cast<f32>(dt);
        auto view = r.view<engine::sim::Transform, engine::sim::PrevTransform>();
        for (const entt::entity e : view) {
            auto& tr = view.get<engine::sim::Transform>(e);
            auto& prev = view.get<engine::sim::PrevTransform>(e);
            prev.position = tr.position;
            tr.position.x += step;
        }
    });

    nb::Bench b;
    b.title("SimWorld::tick (256 Active Entities)").unit("tick").warmup(100).minEpochIterations(2000);
    b.run("SimWorld::tick 256 entities (Transform+PrevTransform)", [&] {
        world.tick(1.0 / 60.0);
        nb::doNotOptimizeAway(reg.storage<engine::sim::Transform>().size());
    });
}

void bench_frame_arena_ui_and_batching() {
    std::cout << "\n=== 5. Per-Frame Arena UI Draw List vs Heap std::vector (1024 quads/frame) ===\n";
    constexpr usize kQuads = 1024u;
    FrameArena frame_arena{usize{4} * 1024 * 1024, usize{64} * 1024};

    nb::Bench b;
    b.title("1024 UI Quads / Frame").unit("frame").warmup(50).minEpochIterations(500);

    b.run("heap std::vector<UiDrawQuad> (new per frame)", [&] {
        std::vector<engine::client::UiDrawQuad> list;
        for (usize i = 0; i < kQuads; ++i) {
            list.push_back(
                engine::client::UiDrawQuad{{static_cast<f32>(i), 0.0f, 32.0f, 16.0f}, {1, 1, 1, 1}, 10u, 0u});
        }
        nb::doNotOptimizeAway(list.data());
    });

    b.run("FrameArena ArenaUiDrawList (0 heap allocs/frame)", [&] {
        frame_arena.swap(false);
        engine::client::ArenaUiDrawList list{frame_arena.current(), kQuads};
        for (usize i = 0; i < kQuads; ++i) {
            (void)list.push_quad(
                engine::client::UiDrawQuad{{static_cast<f32>(i), 0.0f, 32.0f, 16.0f}, {1, 1, 1, 1}, 10u, 0u});
        }
        nb::doNotOptimizeAway(list.quads().data());
    });
}

void bench_bounded_lru_vs_uncached() {
    std::cout << "\n=== 6. Bounded O(1) LRU Cache vs Uncached Archive/LZ77 Parse (64 KiB payload) ===\n";
    constexpr usize kPayloadBytes = 64u * 1024u;
    std::vector<byte> raw(kPayloadBytes, byte{0x5A});
    for (usize i = 0; i < kPayloadBytes; ++i) raw[i] = static_cast<byte>((i * 131u) & 0xFFu);

    auto simulate_parse_decompress = [](ByteSpan in) -> std::vector<byte> {
        std::vector<byte> out(in.size());
        u64 acc = 0u;
        for (usize i = 0; i < in.size(); ++i) {
            acc = foundation::base::fnv1a64_mix_u64(acc, static_cast<u8>(in[i]));
            out[i] = static_cast<byte>(static_cast<u8>(in[i]) ^ static_cast<u8>(acc));
        }
        return out;
    };

    BoundedLruCache<u32, std::shared_ptr<const std::vector<byte>>> cache{64u, usize{16} * 1024 * 1024};
    for (u32 k = 0; k < 16u; ++k) {
        auto parsed = std::make_shared<const std::vector<byte>>(simulate_parse_decompress(raw));
        (void)cache.put(k, std::move(parsed), kPayloadBytes);
    }

    nb::Bench b;
    b.title("64 KiB Asset Fetch (16-area working set)").unit("fetch").warmup(50).minEpochIterations(500);

    b.run("uncached parse + decompress (64 KiB)", [&] {
        auto res = simulate_parse_decompress(raw);
        nb::doNotOptimizeAway(res.data());
    });

    u32 idx = 0;
    b.run("BoundedLruCache O(1) hit (16 MiB cap)", [&] {
        auto* hit = cache.find(idx++ & 15u);
        nb::doNotOptimizeAway(hit);
    });
}

void bench_rhi_coalesced_and_dedup() {
    std::cout << "\n=== 7. RHI Coalesced Staging + Content-Hash Texture/VB Deduplication ===\n";
    engine::rhi::Device dev;
    const auto tex = dev.create_texture({256u, 256u, 1u, engine::rhi::TextureFormat::RGBA8Unorm, "atlas", false, true});
    const auto vb = dev.create_buffer({65536u, 32u, "terrain_vb", engine::rhi::BufferUsage::Vertex});
    std::vector<byte> pixels(256u * 256u * 4u, byte{0x7F});
    std::vector<byte> verts(65536u, byte{0x33});

    // Warm resident content
    dev.begin_upload_batch();
    (void)dev.upload_texture_rgba8(tex, pixels);
    (void)dev.upload_buffer(vb, verts);
    (void)dev.end_upload_batch();
    dev.reset_upload_stats();

    nb::Bench b;
    b.title("Steady-State Frame Upload (256x256 Atlas + 64 KiB Terrain VB)")
        .unit("frame")
        .warmup(50)
        .minEpochIterations(200);

    b.run("coalesced + hash-deduplicated steady frame", [&] {
        dev.begin_upload_batch();
        const bool ok1 = dev.upload_texture_rgba8(tex, pixels);
        const bool ok2 = dev.upload_buffer(vb, verts);
        const bool ok3 = dev.end_upload_batch();
        nb::doNotOptimizeAway(ok1 && ok2 && ok3);
    });

    const auto st = dev.upload_stats();
    std::cout << "RHI steady-state upload telemetry: skipped_dedup=" << st.uploads_skipped_dedup
              << ", staging_submits=" << st.staging_submits << ", bytes_uploaded=" << st.bytes_uploaded << "\n";
    dev.destroy_buffer(vb);
    dev.destroy_texture(tex);
}

void bench_async_snapshot_compression() {
    std::cout << "\n=== 8. Sync vs Async Zstd Snapshot Compression (256 entities) ===\n";
    engine::sim::SimWorld world;
    auto& reg = world.registry();
    for (u32 i = 0; i < 256u; ++i) {
        const auto e = reg.create();
        reg.emplace<engine::sim::Transform>(e, engine::sim::Transform{Vec3{static_cast<f32>(i), 1.0f, 2.0f}});
        reg.emplace<engine::sim::PrevTransform>(e, engine::sim::PrevTransform{Vec3{static_cast<f32>(i), 1.0f, 2.0f}});
        reg.emplace<engine::sim::Name>(e, engine::sim::Name{StrId{"actor_" + std::to_string(i)}});
    }
    const auto raw = engine::sim::save_world_binary(reg, &world.dynamic_storage(), &world.mod_saves());
    const auto comp = engine::sim::compress_snapshot_bytes(ByteSpan{raw.bytes.data(), raw.bytes.size()}, 3);
    std::cout << "Snapshot size: raw=" << raw.bytes.size() << " B, compressed(SNPZ)=" << comp.bytes.size() << " B ("
              << (100.0 * static_cast<f64>(comp.bytes.size()) / static_cast<f64>(raw.bytes.size())) << "% of raw)\n";

    JobSystem jobs{1u};
    engine::sim::AsyncSnapshotSaver saver{jobs};

    nb::Bench b;
    b.title("Snapshot Compression Main-Thread Cost").unit("save").warmup(20).minEpochIterations(100);

    b.run("sync Zstd compress (deterministic mode)", [&] { saver.submit(raw, nullptr, false, 3); });

    b.run("async Zstd compress submit (non-blocking main thread)", [&] { saver.submit(raw, nullptr, true, 3); });
    saver.wait_all();
}

} // namespace

int main() {
    try {
        bench_allocators();
        {
            ankerl::nanobench::Bench arena_bench;
            bench_arena(arena_bench);
        }
        {
            ankerl::nanobench::Bench ecs;
            bench_ecs(ecs);
        }
        {
            ankerl::nanobench::Bench dispatch;
            bench_dispatch(dispatch);
        }
        {
            ankerl::nanobench::Bench fields;
            bench_script_fields(fields);
        }
        bench_hash_maps();
        bench_simd();
        bench_audio_simd();
        bench_audio_engine_reverb();
        bench_sim_world_tick();
        bench_frame_arena_ui_and_batching();
        bench_bounded_lru_vs_uncached();
        bench_rhi_coalesced_and_dedup();
        bench_async_snapshot_compression();
    } catch (const std::exception& err) {
        std::cerr << "benchmark failed: " << err.what() << '\n';
        return 1;
    }
    return 0;
}
