#include <engine/core/math.hpp>
#include <engine/core/math/batch_simd.hpp>
#include <engine/core/math/pixel_simd.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/arena_resource.hpp>
#include <engine/core/memory/gameplay_tags.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <mimalloc.h>
#include <nanobench.h>

#if defined(ENGINE_HAS_HWY)
  #if defined(__GNUC__) || defined(__clang__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wconversion"
    #pragma GCC diagnostic ignored "-Wsign-conversion"
  #endif
  #include <hwy/highway.h>
  #if defined(__GNUC__) || defined(__clang__)
    #pragma GCC diagnostic pop
  #endif
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory_resource>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

using namespace core;
namespace nb = ankerl::nanobench;

constexpr usize kBatchCount = 64;
constexpr usize kMaxAllocSize = 256;
constexpr usize kMaxAlign = 64;
constexpr usize kLinearBytes = usize{64} * 1024;
constexpr usize kVirtualReserveBytes = usize{4} * 1024 * 1024;
constexpr usize kVirtualCommitBytes = usize{64} * 1024;

static_assert(kBatchCount * (kMaxAllocSize + kMaxAlign) <= kLinearBytes, "arena batch can overflow linear storage");
static_assert(kBatchCount * (kMaxAllocSize + kMaxAlign) <= kVirtualReserveBytes, "arena batch can overflow reserve");

[[nodiscard]] constexpr usize BatchAllocSize(usize index) noexcept {
    return usize{32} + (index & usize{7}) * usize{32};
}

[[nodiscard]] constexpr usize BatchAllocAlign(usize index) noexcept {
    return usize{8} << (index & usize{3});
}

static_assert(BatchAllocSize(kBatchCount - 1) <= kMaxAllocSize, "batch size pattern exceeds assumed maximum");
static_assert(BatchAllocAlign(kBatchCount - 1) <= kMaxAlign, "batch alignment pattern exceeds assumed maximum");

template <class AllocFn> [[nodiscard]] u64 AccumulateBatch(AllocFn&& alloc, u32 salt) {
    u64 checksum = 0;
    for (usize i = 0; i < kBatchCount; ++i) {
        const usize size = BatchAllocSize(i);
        const usize alignment = BatchAllocAlign(i);
        byte* const ptr = static_cast<byte*>(alloc(size, alignment));
        nb::doNotOptimizeAway(ptr);
        const u8 value = static_cast<u8>((i + salt) & 0xFFu);
        const u8 flipped = static_cast<u8>(value ^ u8{0x5A});
        ptr[0] = static_cast<byte>(value);
        ptr[size - 1] = static_cast<byte>(flipped);
        checksum += static_cast<u64>(reinterpret_cast<uptr>(ptr));
        checksum += static_cast<u64>(std::to_integer<u8>(ptr[0]));
        checksum += static_cast<u64>(std::to_integer<u8>(ptr[size - 1]));
    }
    nb::doNotOptimizeAway(checksum);
    return checksum;
}

template <class Arena> [[nodiscard]] u64 RunArenaBatch(Arena& arena, u32 salt) noexcept {
    const ArenaMark mark = arena.Mark();
    const u64 checksum =
        AccumulateBatch([&arena](usize size, usize alignment) { return arena.AllocBytes(size, alignment); }, salt);
    arena.Rewind(mark);
    return checksum;
}

template <class Arena> [[nodiscard]] u64 RunPmrBatch(std::pmr::memory_resource& resource, Arena& arena, u32 salt) {
    const ArenaMark mark = arena.Mark();
    const u64 checksum =
        AccumulateBatch([&resource](usize size, usize alignment) { return resource.allocate(size, alignment); }, salt);
    arena.Rewind(mark);
    return checksum;
}

template <class Arena> [[nodiscard]] bool ArenaBatchFits(Arena& arena) noexcept {
    const ArenaMark mark = arena.Mark();
    for (usize i = 0; i < kBatchCount; ++i) {
        if (arena.AllocBytes(BatchAllocSize(i), BatchAllocAlign(i)) == nullptr) {
            arena.Rewind(mark);
            return false;
        }
    }
    arena.Rewind(mark);
    return true;
}

struct BenchActor {
    Vec3 position{0.0f};
    Vec3 velocity{1.0f, 0.0f, 0.5f};
    i64 hp = 1000;
    u32 flags = 1u;
};

struct BenchActorTag {};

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

void BenchArena(ankerl::nanobench::Bench& bench) {
    bench.title("Arena Batch Alloc + Rewind (64 allocs)").unit("batch").warmup(100).minEpochIterations(100);

    alignas(kMaxAlign) std::array<byte, kLinearBytes> linear_storage{};
    LinearArena linear{MutByteSpan{linear_storage}};
    VirtualArena virtual_arena{VirtualArenaConfig{kVirtualReserveBytes, kVirtualCommitBytes}};
    memory::ArenaResource linear_pmr{linear};
    memory::ArenaResource virtual_pmr{virtual_arena};

    if (!ArenaBatchFits(linear) || !ArenaBatchFits(virtual_arena)) std::abort();
    {
        ScratchGuard outer = AcquireScratch();
        VirtualArena& outer_arena = outer.Arena();
        const std::array<const VirtualArena*, 1> conflicts{&outer_arena};
        ScratchGuard inner = AcquireScratch(conflicts);
        if ((&inner.Arena() == &outer_arena) || !ArenaBatchFits(outer_arena) || !ArenaBatchFits(inner.Arena())) {
            std::abort();
        }
    }

    bench.run("LinearArena direct", [&] {
        const u64 checksum = RunArenaBatch(linear, 1);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("VirtualArena direct", [&] {
        const u64 checksum = RunArenaBatch(virtual_arena, 2);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("PMR<LinearArena>", [&] {
        const u64 checksum = RunPmrBatch(linear_pmr, linear, 5);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("PMR<VirtualArena>", [&] {
        const u64 checksum = RunPmrBatch(virtual_pmr, virtual_arena, 6);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("acquire_scratch nested 2 guards", [&] {
        ScratchGuard outer = AcquireScratch();
        VirtualArena& outer_arena = outer.Arena();
        const std::array<const VirtualArena*, 1> conflicts{&outer_arena};
        u64 checksum = RunArenaBatch(outer_arena, 7);
        {
            ScratchGuard inner = AcquireScratch(conflicts);
            checksum += RunArenaBatch(inner.Arena(), 8);
        }
        nb::doNotOptimizeAway(checksum);
    });

    // BasicArena modern allocator contract benchmarks vs C heap (malloc/realloc/free).
    bench.title("BasicArena Contract vs C Heap").unit("op").warmup(1000).minEpochIterations(50000);

    constexpr usize kAllocBytes = 256u;
    constexpr usize kGrowBytes = 1024u;

    bench.run("BasicArena alloc (zero-init 256B)", [&] {
        const ArenaMark mark = linear.Mark();
        auto* p = linear.Alloc<u64>(kAllocBytes / sizeof(u64));
        nb::doNotOptimizeAway(p);
        linear.Rewind(mark);
    });

    bench.run("BasicArena alloc_no_zero (256B)", [&] {
        const ArenaMark mark = linear.Mark();
        auto* p = linear.AllocNoZero<u64>(kAllocBytes / sizeof(u64));
        nb::doNotOptimizeAway(p);
        linear.Rewind(mark);
    });

    bench.run("BasicArena realloc_bytes O(1) grow 256B->1KiB", [&] {
        const ArenaMark mark = linear.Mark();
        void* p = linear.AllocBytesNoZero(kAllocBytes, kDefaultAlign);
        p = linear.ReallocBytes(p, kAllocBytes, kGrowBytes, kDefaultAlign);
        nb::doNotOptimizeAway(p);
        linear.Rewind(mark);
    });

    bench.run("BasicArena free_last LIFO reuse (256B)", [&] {
        void* p = linear.AllocBytesNoZero(kAllocBytes, kDefaultAlign);
        nb::doNotOptimizeAway(p);
        const bool ok = linear.FreeLast(p);
        nb::doNotOptimizeAway(ok);
    });

    bench.run("std::malloc + std::realloc + std::free (256B->1KiB)", [&] {
        void* p = std::malloc(kAllocBytes);
        void* grown = std::realloc(p, kGrowBytes);
        if (grown != nullptr) p = grown;
        nb::doNotOptimizeAway(p);
        std::free(p);
    });

    bench.run("std::malloc + std::free (256B)", [&] {
        void* p = std::malloc(kAllocBytes);
        nb::doNotOptimizeAway(p);
        std::free(p);
    });
}

void BenchMath() {
    nb::Bench bench;
    bench.title("engine::math").relative(false);

    const Vec3 pos{3.0f, -2.0f, 5.0f};
    const Quat rot_a = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(35.0f));
    const Quat rot_b = math::QuatFromAxisAngle(Vec3{1.0f, 0.5f, 0.25f}, math::DegToRad(120.0f));
    const Vec3 scl{1.5f, 2.0f, 0.75f};
    const Mat4 rigid = math::ComposeTrs(pos, rot_a, Vec3{1.0f});
    const Vec3 v{1.2f, -3.4f, 5.6f};
    const Ray ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    const Triangle3D tri{Vec3{-2.0f, -2.0f, 0.0f}, Vec3{2.0f, -2.0f, 0.0f}, Vec3{0.0f, 2.0f, 0.0f}};

    bench.run("compose_trs (0-matmul)", [&] {
        const Mat4 m = math::ComposeTrs(pos, rot_a, scl);
        nb::doNotOptimizeAway(m);
    });

    bench.run("inverse_rigid", [&] {
        const Mat4 inv = math::InverseRigid(rigid);
        nb::doNotOptimizeAway(inv);
    });

    bench.run("quat rotate (15-mul Rodrigues)", [&] {
        const Vec3 out = math::Rotate(rot_a, v);
        nb::doNotOptimizeAway(out);
    });

    bench.run("quat nlerp", [&] {
        const Quat out = math::Nlerp(rot_a, rot_b, 0.37f);
        nb::doNotOptimizeAway(out);
    });

    bench.run("quat slerp", [&] {
        const Quat out = math::Slerp(rot_a, rot_b, 0.37f);
        nb::doNotOptimizeAway(out);
    });

    bench.run("intersect_ray_triangle", [&] {
        const auto hit = IntersectRayTriangle(ray, tri);
        nb::doNotOptimizeAway(hit);
    });

    constexpr usize kBatch = 4096u;
    std::vector<Vec3> pts_in(kBatch);
    std::vector<Vec3> pts_out(kBatch);
    std::vector<f32> cx(kBatch);
    std::vector<f32> cy(kBatch);
    std::vector<f32> cz(kBatch);
    std::vector<f32> rad(kBatch, 1.5f);
    std::vector<u8> vis(kBatch, 0u);
    for (usize i = 0; i < kBatch; ++i) {
        const f32 fi = static_cast<f32>(i) * 0.01f;
        pts_in[i] = Vec3{fi, -fi * 0.5f, 2.0f + fi * 0.25f};
        cx[i] = fi - 20.0f;
        cy[i] = (i % 7u) ? 0.5f : 50.0f;
        cz[i] = -5.0f - static_cast<f32>(i % 20u);
    }
    const Frustum frustum{{
        Plane{Vec3{1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{-1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, -1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 0.0f, -1.0f}, -0.1f},
        Plane{Vec3{0.0f, 0.0f, 1.0f}, 100.0f},
    }};

    bench.run("TransformPointsMat4Batch (4k Vec3)", [&] {
        core::math::TransformPointsMat4Batch(rigid, pts_in.data(), pts_out.data(), kBatch);
        nb::doNotOptimizeAway(pts_out.data());
    });

    bench.run("CullSpheresFrustumBatch (4k spheres)", [&] {
        core::math::CullSpheresFrustumBatch(frustum, cx.data(), cy.data(), cz.data(), rad.data(), vis.data(), kBatch);
        nb::doNotOptimizeAway(vis.data());
    });
}

void BenchSlotMap(ankerl::nanobench::Bench& bench) {
    constexpr usize kCount = 4096u;
    core::memory::SlotMap<BenchActor, BenchActorTag> actors;
    std::vector<core::memory::SlotHandle<BenchActorTag>> handles;
    handles.reserve(kCount);
    for (usize i = 0; i < kCount; ++i) {
        handles.push_back(actors.Emplace(BenchActor{Vec3{static_cast<f32>(i), 0.0f, 0.0f}}));
    }

    bench.title("SlotMap + GameplayTag").unit("op").warmup(50).minEpochIterations(500);

    bench.run("SlotMap<Actor> dense iterate 4096", [&] {
        f32 acc = 0.0f;
        for (BenchActor& a : actors.Values()) {
            a.position += a.velocity * 0.016f;
            acc += a.position.x;
        }
        nb::doNotOptimizeAway(acc);
    });

    bench.run("SlotMap<Actor> handle lookup 4096", [&] {
        i64 sum = 0;
        for (const auto h : handles) {
            if (const BenchActor* a = actors.Find(h)) sum += a->hp;
        }
        nb::doNotOptimizeAway(sum);
    });

    core::memory::TagSet tags;
    tags.Add("State.Debuff.Stun");
    tags.Add("Element.Fire");
    const core::StrID prefix{"State.Debuff"};
    bench.run("TagSet MatchesPrefix", [&] {
        const bool hit = tags.HasPrefix(prefix);
        nb::doNotOptimizeAway(hit);
    });
}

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
