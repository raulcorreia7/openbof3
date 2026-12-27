#include <engine/core/math/batch_simd.hpp>
#include <engine/core/math/pixel_simd.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/strings.hpp>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#include <ankerl/unordered_dense.h>
#include <mimalloc.h>
#include <nanobench.h>

#if defined(ENGINE_HAS_HWY)
  #include <hwy/highway.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

using namespace core;
namespace nb = ankerl::nanobench;

usize CurrentRssKib() {
    std::ifstream f("/proc/self/status");
    std::string line;
    while (std::getline(f, line)) {
        if (line.starts_with("VmRSS:")) {
            return static_cast<usize>(std::strtoull(line.c_str() + 6, nullptr, 10));
        }
    }
    return 0;
}

template <class AllocFn, class FreeFn> f64 MeasureP99Ns(AllocFn&& alloc_fn, FreeFn&& free_fn, usize iters) {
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

} // namespace

void BenchAllocators() {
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

    core::VirtualArena varena{core::VirtualArenaConfig{usize{4} * 1024 * 1024, usize{64} * 1024}};
    idx = 0;
    b.run("VirtualArena bump+rewind", [&] {
        const auto m = varena.Mark();
        void* p = varena.AllocBytes(64 + (idx++ & 7u) * 64, 16u);
        nb::doNotOptimizeAway(p);
        varena.Rewind(m);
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

    const f64 p99_sys = MeasureP99Ns([](usize s) { return std::malloc(s); }, [](void* p) { std::free(p); }, 20000);
    const f64 p99_mi = MeasureP99Ns([](usize s) { return mi_malloc(s); }, [](void* p) { mi_free(p); }, 20000);
    const f64 p99_arena =
        MeasureP99Ns([&](usize s) { return varena.AllocBytes(s, 16u); }, [&](void*) { varena.clear(); }, 20000);

    // RSS before/after purge on 32 MiB burst
    std::vector<void*> burst;
    burst.reserve(8192);
    for (usize i = 0; i < 8192; ++i) {
        void* p = mi_malloc(4096);
        std::memset(p, 1, 4096);
        burst.push_back(p);
    }
    const usize rss_peak = CurrentRssKib();
    for (void* p : burst) mi_free(p);
    mi_collect(true);
    const usize rss_after_mi = CurrentRssKib();

    std::cout << "4-thread (400k ops): system=" << mt_sys << "ms, mimalloc=" << mt_mi << "ms\n";
    std::cout << "p99 latency (ns): system=" << p99_sys << ", mimalloc=" << p99_mi << ", VirtualArena=" << p99_arena
              << "\n";
    std::cout << "mimalloc 32MiB burst RSS (KiB): peak=" << rss_peak << ", after_mi_collect=" << rss_after_mi << "\n";
}

void BenchHashMaps() {
    std::cout << "\n=== 2. Hash Map Benchmarks (ankerl::unordered_dense vs std::unordered_map) ===\n";
    constexpr usize kKeys = 10'000;
    std::vector<StrID> keys;
    keys.reserve(kKeys);
    std::unordered_map<StrID, u32> std_map;
    ankerl::unordered_dense::map<StrID, u32> dense_map;
    std_map.reserve(kKeys);
    dense_map.reserve(kKeys);

    for (usize i = 0; i < kKeys; ++i) {
        const Str s = "asset_key_benchmark_" + std::to_string(i);
        const StrID id{s};
        keys.push_back(id);
        std_map.emplace(id, static_cast<u32>(i));
        dense_map.emplace(id, static_cast<u32>(i));
    }

    nb::Bench b;
    b.title("10k StrID Lookups").unit("batch").warmup(50).minEpochIterations(200);

    b.run("std::unordered_map<StrID, u32>", [&] {
        u64 acc = 0;
        for (const StrID k : keys) {
            const auto it = std_map.find(k);
            if (it != std_map.end()) acc += it->second;
        }
        nb::doNotOptimizeAway(acc);
    });

    b.run("ankerl::unordered_dense::map<StrID, u32>", [&] {
        u64 acc = 0;
        for (const StrID k : keys) {
            const auto it = dense_map.find(k);
            if (it != dense_map.end()) acc += it->second;
        }
        nb::doNotOptimizeAway(acc);
    });
}

void BenchSimd() {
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

    bench.run("core::math::LerpF32Batch (64k floats)", [&] {
        core::math::LerpF32Batch(a.data(), b_vec.data(), out.data(), kCount, alpha);
        nb::doNotOptimizeAway(out.data());
    });

#if defined(ENGINE_HAS_HWY)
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

    constexpr usize kFramePixels = 320u * 240u;
    std::vector<u16> rgb555(kFramePixels);
    std::vector<u8> clut_idx(kFramePixels);
    std::vector<u32> palette(256u);
    std::vector<u8> rgba_out(kFramePixels * 4u);
    for (usize i = 0; i < kFramePixels; ++i) {
        rgb555[i] = static_cast<u16>((i * 137u) & 0x7FFFu);
        clut_idx[i] = static_cast<u8>(i & 0xFFu);
    }
    for (usize i = 0; i < 256u; ++i) {
        palette[i] =
            0xFF000000u | (static_cast<u32>(i) << 16u) | (static_cast<u32>(255u - i) << 8u) | static_cast<u32>(i);
    }

    bench.run("UnpackRgb555ToRgba8 (320x240)", [&] {
        core::UnpackRgb555ToRgba8(rgb555.data(), rgba_out.data(), kFramePixels, true);
        nb::doNotOptimizeAway(rgba_out.data());
    });

    bench.run("ExpandClut8ToRgba8 (320x240)", [&] {
        core::ExpandClut8ToRgba8(clut_idx.data(), palette.data(), rgba_out.data(), kFramePixels);
        nb::doNotOptimizeAway(rgba_out.data());
    });
}
