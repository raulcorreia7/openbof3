#include <engine/core/format_adapters.hpp>
#include <engine/core/hardware_caps.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/math/batch_simd.hpp>
#include <engine/core/math/pixel_simd.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace core;
using namespace core::literals;

// Valid 1x1 RGBA PNG (67 bytes).
constexpr u8 kValidPng1x1[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

TEST_CASE("perf_primitives: RuntimePerfConfig clamps non-vanilla toggles in deterministic/vanilla modes") {
    auto cfg = RuntimePerfConfig::Fluid(240u);
    CHECK(cfg.high_hz_interpolation);
    CHECK(cfg.late_latch_input);
    CHECK(cfg.async_save_compression);
    CHECK(cfg.predictive_prefetch);
    CHECK(cfg.mod_live_reload);
    CHECK(cfg.present_hz == 240u);

    cfg.deterministic_mode = true;
    const auto det = cfg.Effective();
    CHECK_FALSE(det.high_hz_interpolation);
    CHECK_FALSE(det.late_latch_input);
    CHECK_FALSE(det.async_save_compression);
    CHECK_FALSE(det.predictive_prefetch);
    CHECK_FALSE(det.mod_live_reload);
    CHECK(det.present_hz == 60u);

    auto van = RuntimePerfConfig::Fluid(144u);
    van.vanilla_mode = true;
    const auto eff = van.Effective();
    CHECK_FALSE(eff.high_hz_interpolation);
    CHECK_FALSE(eff.late_latch_input);
    CHECK_FALSE(eff.async_save_compression);
    CHECK_FALSE(eff.predictive_prefetch);
    CHECK_FALSE(eff.mod_live_reload);
    CHECK(eff.present_hz == 60u);

    // Hardware-aware default cache sizing (RPi3 <= 2 GB tight budget vs Steam Deck / desktop generous budget).
    constexpr usize kMiB = usize{1024} * 1024u;
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(0u) == 16u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(1024u) == 4u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(2048u) == 4u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(4096u) == 16u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(8192u) == 32u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(16384u) == 64u * kMiB);
    CHECK(RuntimePerfConfig::DefaultCacheBudgetForRamMb(32768u) == 64u * kMiB);

    const auto rpi3 = RuntimePerfConfig{}.WithSystemRamMb(1024u).Effective();
    CHECK(rpi3.lru_cache_budget_bytes == 4u * kMiB);
    CHECK(rpi3.texture_cache_budget_bytes == 4u * kMiB);

    const auto deck = RuntimePerfConfig::Fluid(90u).WithSystemRamMb(16384u).Effective();
    CHECK(deck.lru_cache_budget_bytes == 64u * kMiB);
    CHECK(deck.texture_cache_budget_bytes == 64u * kMiB);
}

TEST_CASE("perf_primitives: BoundedLRUCache enforces O(1) MRU and dual entry+byte budgets") {
    BoundedLRUCache<u32, u32> cache{4u, 300u};
    CHECK(cache.Put(1u, 10u, 100u));
    CHECK(cache.Put(2u, 20u, 100u));
    CHECK(cache.Put(3u, 30u, 100u));
    CHECK(cache.size() == 3u);
    CHECK(cache.BytesUsed() == 300u);

    // Touch key 1 so key 2 becomes LRU victim.
    REQUIRE(cache.find(1u) != nullptr);
    CHECK(*cache.find(1u) == 10u);

    // Inserting key 4 (100 bytes) must evict key 2 to stay <= 300 bytes.
    CHECK(cache.Put(4u, 40u, 100u));
    CHECK_FALSE(cache.contains(2u));
    CHECK(cache.contains(1u));
    CHECK(cache.contains(3u));
    CHECK(cache.contains(4u));
    CHECK(cache.BytesUsed() == 300u);

    // Oversized item (> max_bytes) is rejected without corrupting cache.
    CHECK_FALSE(cache.Put(99u, 990u, 500u));
    CHECK(cache.size() == 3u);

    const auto st = cache.Stats();
    CHECK(st.hits >= 2u);
    CHECK(st.evictions == 1u);
}

TEST_CASE("perf_primitives: BoundedLRUCache tombstone cleanup and overflow-safe byte accounting") {
    // Fixed-capacity churn must clean tombstones in place without unbounded hash table doubling.
    BoundedLRUCache<u32, u32> churn{16u, 0u};
    const usize initial_table_cap = churn.TableCapacity();
    for (u32 i = 0u; i < 20000u; ++i) {
        CHECK(churn.Put(i, i * 3u));
    }
    CHECK(churn.size() == 16u);
    CHECK(churn.TableCapacity() == initial_table_cap);
    for (u32 i = 20000u - 16u; i < 20000u; ++i) {
        REQUIRE(churn.find(i) != nullptr);
        CHECK(*churn.find(i) == i * 3u);
    }
    CHECK_FALSE(churn.contains(0u));

    // Overflow-safe m_bytes_used + byte_cost on insertion when near usize::max().
    constexpr usize kMaxUsize = std::numeric_limits<usize>::max();
    BoundedLRUCache<u32, u32> bounded{4u, kMaxUsize};
    CHECK(bounded.Put(1u, 10u, kMaxUsize - 100u));
    CHECK(bounded.Put(2u, 20u, 200u));
    CHECK_FALSE(bounded.contains(1u));
    CHECK(bounded.contains(2u));
    CHECK(bounded.BytesUsed() == 200u);

    // Overflow-safe m_bytes_used + byte_cost on replacement when existing + new cost would wrap usize.
    bounded.clear();
    CHECK(bounded.Put(1u, 10u, kMaxUsize - 100u));
    CHECK(bounded.Put(2u, 20u, 50u));
    CHECK(bounded.BytesUsed() == kMaxUsize - 50u);
    CHECK(bounded.Put(2u, 25u, 200u));
    CHECK_FALSE(bounded.contains(1u));
    REQUIRE(bounded.find(2u) != nullptr);
    CHECK(*bounded.find(2u) == 25u);
    CHECK(bounded.BytesUsed() == 200u);

    // Overflow-safe accounting even with unbounded max_bytes == 0.
    BoundedLRUCache<u32, u32> unbounded{4u, 0u};
    CHECK(unbounded.Put(1u, 10u, kMaxUsize - 10u));
    CHECK(unbounded.Put(2u, 20u, 100u));
    CHECK_FALSE(unbounded.contains(1u));
    CHECK(unbounded.BytesUsed() == 100u);
}

TEST_CASE("perf_primitives: AsyncTextureDecoder decodes off-thread with Wuffs/stb and invalidates cleanly") {
    JobSystem jobs{2u};
    AsyncTextureDecoder decoder{jobs, 16u, usize{1024} * 1024};

    std::vector<byte> png(sizeof(kValidPng1x1));
    std::memcpy(png.data(), kValidPng1x1, sizeof(kValidPng1x1));

    CHECK(decoder.PrefetchPng("mod.tex.hero"_id, png));
    // Duplicate in-flight or cached request deduplicates.
    auto img = decoder.WaitFor("mod.tex.hero"_id);
    REQUIRE(img != nullptr);
    CHECK(img->width == 1u);
    CHECK(img->height == 1u);
    CHECK(img->rgba8.size() == 4u);

    CHECK_FALSE(decoder.PrefetchPng("mod.tex.hero"_id, png));
    CHECK(decoder.TryGet("mod.tex.hero"_id) != nullptr);

    // Live-reload invalidation removes cached texture so next prefetch re-decodes.
    CHECK(decoder.Invalidate("mod.tex.hero"_id));
    CHECK(decoder.TryGet("mod.tex.hero"_id) == nullptr);
    CHECK(decoder.Stats().completed_decodes == 1u);
}

TEST_CASE("perf_primitives: CpuFeatures and UnpackRgb24ToRgba8 runtime SIMD match scalar across all tail lengths") {
    const CpuCapabilities& caps = CpuFeatures();
    CHECK(caps.logical_cores >= 1u);
    CHECK(!CpuSimdLevelName(caps.simd_level).empty());
    CHECK(PixelSimdTargetName() != nullptr);

    for (usize count = 0u; count <= 67u; ++count) {
        std::vector<u8> src(count * 3u);
        for (usize i = 0u; i < src.size(); ++i) src[i] = static_cast<u8>((i * 37u + 13u) & 0xFFu);
        std::vector<u8> dst(count * 4u, 0u);
        UnpackRgb24ToRgba8(src.data(), dst.data(), count);
        for (usize p = 0u; p < count; ++p) {
            CHECK(dst[p * 4u + 0u] == src[p * 3u + 0u]);
            CHECK(dst[p * 4u + 1u] == src[p * 3u + 1u]);
            CHECK(dst[p * 4u + 2u] == src[p * 3u + 2u]);
            CHECK(dst[p * 4u + 3u] == 0xFFu);
        }
    }

    constexpr usize kFramePixels = 320u * 240u;
    std::vector<u8> frame_src(kFramePixels * 3u, 0x5Au);
    std::vector<u8> frame_dst(kFramePixels * 4u, 0u);
    UnpackRgb24ToRgba8(frame_src.data(), frame_dst.data(), kFramePixels);
    CHECK(frame_dst[0] == 0x5Au);
    CHECK(frame_dst[3] == 0xFFu);
    CHECK(frame_dst.back() == 0xFFu);
}

TEST_CASE("perf_primitives: UnpackRgb555ToRgba8 and ExpandClut8ToRgba8 match scalar 0-LSB across tail lengths") {
    auto expected_ch = [](u16 v5) -> u8 { return static_cast<u8>((static_cast<u32>(v5) * 255u) / 31u); };

    for (bool zero_transparent : {false, true}) {
        for (usize count = 0u; count <= 67u; ++count) {
            std::vector<u16> src(count);
            for (usize i = 0u; i < count; ++i) {
                src[i] = (i % 9u == 0u) ? u16{0u} : static_cast<u16>((i * 211u + 17u) & 0xFFFFu);
            }
            std::vector<u8> dst(count * 4u, 0xCCu);
            UnpackRgb555ToRgba8(src.data(), dst.data(), count, zero_transparent);
            for (usize p = 0u; p < count; ++p) {
                const u16 w = src[p];
                if (zero_transparent && w == 0u) {
                    CHECK(dst[p * 4u + 0u] == 0u);
                    CHECK(dst[p * 4u + 1u] == 0u);
                    CHECK(dst[p * 4u + 2u] == 0u);
                    CHECK(dst[p * 4u + 3u] == 0u);
                } else {
                    CHECK(dst[p * 4u + 0u] == expected_ch(static_cast<u16>(w & 31u)));
                    CHECK(dst[p * 4u + 1u] == expected_ch(static_cast<u16>((w >> 5u) & 31u)));
                    CHECK(dst[p * 4u + 2u] == expected_ch(static_cast<u16>((w >> 10u) & 31u)));
                    CHECK(dst[p * 4u + 3u] == 0xFFu);
                }
            }
        }
    }

    std::vector<u32> palette(256u);
    for (usize i = 0u; i < 256u; ++i) {
        palette[i] = (static_cast<u32>((i * 3u) & 0xFFu)) | (static_cast<u32>((i * 5u) & 0xFFu) << 8u) |
                     (static_cast<u32>((i * 7u) & 0xFFu) << 16u) | (static_cast<u32>((i == 0u ? 0u : 255u)) << 24u);
    }
    for (usize count = 0u; count <= 67u; ++count) {
        std::vector<u8> idx(count);
        for (usize i = 0u; i < count; ++i) idx[i] = static_cast<u8>((i * 29u + 3u) & 0xFFu);
        std::vector<u8> dst(count * 4u, 0u);
        ExpandClut8ToRgba8(idx.data(), palette.data(), dst.data(), count);
        for (usize p = 0u; p < count; ++p) {
            u32 got = 0u;
            std::memcpy(&got, dst.data() + p * 4u, sizeof(u32));
            CHECK(got == palette[idx[p]]);
        }
    }
}

TEST_CASE("perf_primitives: core::math batch SIMD kernels match scalar across tail lengths") {
    CHECK(math::MathSimdTargetName() != nullptr);

    const Quat rot = math::QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, math::DegToRad(42.0f));
    const Mat4 xform = math::ComposeTrs(Vec3{3.0f, -2.0f, 5.0f}, rot, Vec3{1.5f, 0.75f, 2.0f});
    const Frustum frustum{{
        Plane{Vec3{1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{-1.0f, 0.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, -1.0f, 0.0f}, 10.0f},
        Plane{Vec3{0.0f, 0.0f, -1.0f}, -0.1f},
        Plane{Vec3{0.0f, 0.0f, 1.0f}, 100.0f},
    }};

    for (usize count = 0u; count <= 67u; ++count) {
        std::vector<f32> a(count);
        std::vector<f32> b(count);
        std::vector<f32> out(count, 0.0f);
        std::vector<Vec3> pts_in(count);
        std::vector<Vec3> pts_out(count);
        std::vector<f32> cx(count);
        std::vector<f32> cy(count);
        std::vector<f32> cz(count);
        std::vector<f32> rad(count);
        std::vector<u8> vis(count, 255u);

        for (usize i = 0u; i < count; ++i) {
            const f32 fi = static_cast<f32>(i);
            a[i] = fi * 0.25f - 3.0f;
            b[i] = fi * -0.5f + 7.0f;
            pts_in[i] = Vec3{fi * 0.1f - 2.0f, fi * -0.2f + 1.0f, fi * 0.15f - 4.0f};
            cx[i] = (i % 3u == 0u) ? 0.0f : (fi - 30.0f);
            cy[i] = (i % 5u == 0u) ? 0.0f : (fi * 2.0f - 20.0f);
            cz[i] = (i % 2u == 0u) ? -10.0f : 15.0f;
            rad[i] = 1.25f;
        }

        const f32 t = 0.37f;
        math::LerpF32Batch(a.data(), b.data(), out.data(), count, t);
        math::TransformPointsMat4Batch(xform, pts_in.data(), pts_out.data(), count);
        math::CullSpheresFrustumBatch(frustum, cx.data(), cy.data(), cz.data(), rad.data(), vis.data(), count);

        for (usize i = 0u; i < count; ++i) {
            const f32 exp_lerp = a[i] + (b[i] - a[i]) * t;
            CHECK(out[i] == doctest::Approx(exp_lerp).epsilon(1e-5f));

            const Vec4 exp_pt = xform * Vec4{pts_in[i].x, pts_in[i].y, pts_in[i].z, 1.0f};
            CHECK(pts_out[i].x == doctest::Approx(exp_pt.x).epsilon(1e-4f));
            CHECK(pts_out[i].y == doctest::Approx(exp_pt.y).epsilon(1e-4f));
            CHECK(pts_out[i].z == doctest::Approx(exp_pt.z).epsilon(1e-4f));

            const u8 exp_vis = frustum.Intersects(Sphere{Vec3{cx[i], cy[i], cz[i]}, rad[i]}) ? u8{1u} : u8{0u};
            CHECK(vis[i] == exp_vis);
        }
    }
}

} // namespace
