#include <engine/client/nextgen_fx_graph.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/rhi/rhi.hpp>

#include <array>
#include <cmath>
#include <cstdlib>
#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>
#include <vector>

namespace {

using namespace client;
using namespace core;

void PopulateDemoSceneTextures(rhi::Device& device, rhi::TextureHandle hdr_tex, rhi::TextureHandle emissive_tex,
                               u32 width, u32 height) {
    // Render a rich linear scene with warm lantern emissives + cool moonlight gradient into RGBA8 uploadable staging
    // textures (or directly upload RGBA8 if format is RGBA8Unorm).
    std::vector<byte> hdr_rgba(static_cast<usize>(width) * height * 4u, byte{0});
    std::vector<byte> em_rgba(static_cast<usize>(width) * height * 4u, byte{0});
    for (u32 y = 0u; y < height; ++y) {
        const f32 v = static_cast<f32>(y) / static_cast<f32>(std::max(1u, height - 1u));
        for (u32 x = 0u; x < width; ++x) {
            const f32 u = static_cast<f32>(x) / static_cast<f32>(std::max(1u, width - 1u));
            const usize off = (static_cast<usize>(y) * width + x) * 4u;

            // Sky-to-ground gradient + warm stone floor checker in lower half.
            f32 r = 0.08f + 0.14f * (1.0f - v);
            f32 g = 0.12f + 0.18f * (1.0f - v);
            f32 b = 0.22f + 0.30f * (1.0f - v);
            if (v > 0.55f) {
                const bool tile = (((x / 32u) + (y / 32u)) & 1u) == 0u;
                r = tile ? 0.24f : 0.16f;
                g = tile ? 0.20f : 0.14f;
                b = tile ? 0.18f : 0.12f;
            }

            // Two bright emissive lanterns (warm amber on left, cyan crystal on right).
            const f32 dx0 = u - 0.30f;
            const f32 dy0 = v - 0.44f;
            const f32 d0 = std::sqrt(dx0 * dx0 + dy0 * dy0);
            const f32 glow0 = std::exp(-d0 * 14.0f);

            const f32 dx1 = u - 0.70f;
            const f32 dy1 = v - 0.42f;
            const f32 d1 = std::sqrt(dx1 * dx1 + dy1 * dy1);
            const f32 glow1 = std::exp(-d1 * 14.0f);

            f32 er = glow0 * 1.0f + glow1 * 0.15f;
            f32 eg = glow0 * 0.55f + glow1 * 0.85f;
            f32 eb = glow0 * 0.12f + glow1 * 1.0f;

            r = std::clamp(r + er * 0.7f, 0.0f, 1.0f);
            g = std::clamp(g + eg * 0.7f, 0.0f, 1.0f);
            b = std::clamp(b + eb * 0.7f, 0.0f, 1.0f);

            hdr_rgba[off + 0u] = static_cast<byte>(static_cast<u8>(r * 255.0f));
            hdr_rgba[off + 1u] = static_cast<byte>(static_cast<u8>(g * 255.0f));
            hdr_rgba[off + 2u] = static_cast<byte>(static_cast<u8>(b * 255.0f));
            hdr_rgba[off + 3u] = byte{255};

            const f32 core0 = d0 < 0.055f ? 1.0f : 0.0f;
            const f32 core1 = d1 < 0.055f ? 1.0f : 0.0f;
            em_rgba[off + 0u] =
                static_cast<byte>(static_cast<u8>(std::clamp(core0 * 1.0f + core1 * 0.15f, 0.0f, 1.0f) * 255.0f));
            em_rgba[off + 1u] =
                static_cast<byte>(static_cast<u8>(std::clamp(core0 * 0.55f + core1 * 0.90f, 0.0f, 1.0f) * 255.0f));
            em_rgba[off + 2u] =
                static_cast<byte>(static_cast<u8>(std::clamp(core0 * 0.10f + core1 * 1.0f, 0.0f, 1.0f) * 255.0f));
            em_rgba[off + 3u] = byte{255};
        }
    }
    (void)device.UploadTextureRgba8(hdr_tex, ByteSpan{hdr_rgba});
    (void)device.UploadTextureRgba8(emissive_tex, ByteSpan{em_rgba});
}

TEST_CASE("nextgen_fx_graph: FrameGraph GI, particles, and HDR tonemap execute with zero steady-state allocs") {
    rhi::Device device;
    REQUIRE(device.IsReady());

    NextGenFxGraph fx;
    REQUIRE(fx.Initialize(device, rhi::TextureFormat::RGBA8Unorm, 256u));
    CHECK(fx.IsReady());

    GpuParticleSystem particles;
    particles.Reserve(256u);
    particles.SetPreset(MakeSparkEmitterPreset());
    particles.SetSocketTransform(Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f});
    particles.QueueBurst(48u);
    core::Xoshiro256PlusPlus rng{0x1234'5678ULL};
    particles.Step(1.0f / 60.0f, rng);
    REQUIRE(particles.LiveCount() > 0u);

    FrameArena frame_arena{usize{4} * 1024u * 1024u, usize{64} * 1024u};
    FrameGraph fg;

    constexpr std::array<TonemapOperator, 4> kOps{
        TonemapOperator::Bypass,
        TonemapOperator::KhronosPbrNeutral,
        TonemapOperator::AgX,
        TonemapOperator::Aces20,
    };

    // Warm up FrameGraph vectors, FrameArena ping-pong buffers, and RHI pools across all 4 tonemap operators.
    for (const TonemapOperator op : kOps) {
        frame_arena.swap(false);
        fg.BindFrameArena(frame_arena);
        fg.Reset();
        NextGenFxFrameParams params{};
        params.width = 320u;
        params.height = 180u;
        params.tonemap = op;
        params.radiance_cascades = kRadianceCascadeLevels;
        params.enable_particles = true;
        params.enable_compute_particles = (rhi::Device::Backend() == rhi::RHIBackendKind::Null);
        params.particles = &particles;
        const NextGenFxBuildResult res = fx.Build(fg, device, params);
        CHECK(res.active_cascades == kRadianceCascadeLevels);
        CHECK(res.particle_quads_staged == particles.LiveCount());
        CHECK(res.tonemap_op == op);
        const FGCompileResult compiled = fg.Compile();
        CHECK(compiled.culled_passes == 0u);
        CHECK(compiled.alive_passes >= 7u);
        CHECK(compiled.derived_barriers > 0u);
        const rhi::FrameStats stats = fg.Execute(device);
        CHECK(stats.pass_count + stats.compute_pass_count == compiled.alive_passes);
        CHECK(stats.compute_pass_count == (res.compute_dispatched ? 1u : 0u));
    }

    // Measure 60 steady-state frames: MUST incur ZERO heap allocations on Null RHI!
    if (rhi::Device::Backend() == rhi::RHIBackendKind::Null) {
        fixtures::AllocationCounter counter;
        u64 hash_acc = 0u;
        for (u32 frame = 0u; frame < 60u; ++frame) {
            frame_arena.swap(false);
            fg.BindFrameArena(frame_arena);
            fg.Reset();
            NextGenFxFrameParams params{};
            params.width = 320u;
            params.height = 180u;
            params.tonemap = kOps[frame % kOps.size()];
            params.radiance_cascades = kRadianceCascadeLevels;
            params.enable_particles = true;
            params.enable_compute_particles = true;
            params.particles = &particles;
            (void)fx.Build(fg, device, params);
            (void)fg.Compile();
            hash_acc ^= fg.Execute(device).frame_hash;
        }
        const u64 allocs = counter.Finish();
        CHECK(hash_acc != 0u);
        REQUIRE_MESSAGE(allocs == 0u, "NextGenFxGraph steady-state FrameGraph build+execute allocated on heap!");
    }

    fx.Shutdown(device);
}

TEST_CASE("nextgen_fx_graph: gi_volumetrics BuildLightingGiPipeline incurs zero steady-state allocs") {
    if (rhi::Device::Backend() != rhi::RHIBackendKind::Null) return;
    rhi::Device device;
    FrameArena frame_arena{usize{4} * 1024u * 1024u, usize{64} * 1024u};
    FrameGraph fg;

    LightingGiFrameConfig cfg{};
    cfg.caps.supports_hdr_float = true;
    cfg.caps.supports_compute = true;
    cfg.caps.supports_depth_mrt = true;
    cfg.caps.supports_msaa_4x = true;
    cfg.caps.max_fragment_samplers = 16u;
    cfg.viewport_width = 640u;
    cfg.viewport_height = 360u;
    cfg.shadow_quality = LightingQuality::Ultra;
    cfg.gi.quality = LightingQuality::Ultra;
    cfg.gi.cascade_levels = kRadianceCascadeLevels;

    auto run_once = [&]() {
        frame_arena.swap(false);
        fg.BindFrameArena(frame_arena);
        fg.Reset();
        const FGResourceHandle hdr =
            fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::RGBA16Float, "hdr"});
        const FGResourceHandle depth =
            fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::D32Float, "depth"});
        const FGResourceHandle em =
            fg.CreateTexture(rhi::TextureDesc{640u, 360u, 1u, rhi::TextureFormat::RGBA16Float, "emissive"});
        fg.AddPass(
            "gbuf", {{hdr, FGAccess::Write}, {depth, FGAccess::Write}, {em, FGAccess::Write}}, false,
            +[](rhi::Device& dev, rhi::CommandListHandle cmd) {
                dev.CmdBeginPass(cmd, rhi::RenderPassDesc{"gbuf", {}, {}, true, Vec4{0.0f}});
                dev.CmdEndPass(cmd);
            });
        (void)BuildLightingGiPipeline(fg, cfg, hdr, depth, em, 4u, true);
        (void)fg.Compile();
        return fg.Execute(device);
    };

    for (int w = 0; w < 3; ++w) (void)run_once();

    fixtures::AllocationCounter counter;
    u32 total_passes = 0u;
    for (int f = 0; f < 60; ++f) {
        total_passes += run_once().pass_count;
    }
    const u64 allocs = counter.Finish();
    CHECK(total_passes > 0u);
    REQUIRE_MESSAGE(allocs == 0u, "BuildLightingGiPipeline steady-state loop allocated on heap!");
}

TEST_CASE("nextgen_fx_graph: SDL_GPU offscreen Bypass vs AgX + Radiance Cascades GI + particles") {
    if (rhi::Device::Backend() != rhi::RHIBackendKind::SDLGPU) return;

    rhi::Device device;
    REQUIRE(device.IsReady());

    constexpr u32 kWidth = 1280u;
    constexpr u32 kHeight = 720u;

    NextGenFxGraph fx;
    REQUIRE(fx.Initialize(device, rhi::TextureFormat::RGBA8Unorm, 256u));

    const rhi::TextureHandle hdr_in = device.CreateTexture(
        rhi::TextureDesc{kWidth, kHeight, 1u, rhi::TextureFormat::RGBA8Unorm, "demo_hdr", true, true});
    const rhi::TextureHandle em_in = device.CreateTexture(
        rhi::TextureDesc{kWidth, kHeight, 1u, rhi::TextureFormat::RGBA8Unorm, "demo_em", true, true});
    const rhi::TextureHandle out_bypass = device.CreateTexture(
        rhi::TextureDesc{kWidth, kHeight, 1u, rhi::TextureFormat::RGBA8Unorm, "out_byp", true, true});
    const rhi::TextureHandle out_agx = device.CreateTexture(
        rhi::TextureDesc{kWidth, kHeight, 1u, rhi::TextureFormat::RGBA8Unorm, "out_agx", true, true});
    REQUIRE(device.Valid(hdr_in));
    REQUIRE(device.Valid(em_in));
    REQUIRE(device.Valid(out_bypass));
    REQUIRE(device.Valid(out_agx));

    PopulateDemoSceneTextures(device, hdr_in, em_in, kWidth, kHeight);

    GpuParticleSystem particles;
    particles.Reserve(128u);
    particles.SetPreset(MakeSparkEmitterPreset());
    core::Xoshiro256PlusPlus rng{0xBEEF'CAFEULL};
    for (u32 i = 0u; i < 64u; ++i) {
        const f32 angle = static_cast<f32>(i) * 0.25f;
        const f32 rad = 1.5f + static_cast<f32>(i % 7u) * 0.55f;
        (void)particles.SpawnParticle(Vec3{std::cos(angle) * rad, std::sin(angle) * rad * 0.7f, 0.0f},
                                      Vec3{std::cos(angle) * 0.5f, 0.6f, 0.0f}, 2.0f);
    }
    particles.Step(1.0f / 60.0f, rng);

    FrameGraph fg;

    // 1. Before: Bypass (no GI, no particles, no vignette).
    {
        fg.Reset();
        NextGenFxFrameParams bypass{};
        bypass.width = kWidth;
        bypass.height = kHeight;
        bypass.tonemap = TonemapOperator::Bypass;
        bypass.exposure = 1.0f;
        bypass.radiance_cascades = 0u;
        bypass.enable_particles = false;
        bypass.vignette_intensity = 0.0f;
        bypass.external_hdr_scene = hdr_in;
        bypass.external_emissive = em_in;
        bypass.external_output_target = out_bypass;
        (void)fx.Build(fg, device, bypass);
        (void)fg.Compile();
        CHECK(fg.Execute(device).pass_count > 0u);
    }

    // 2. After: AgX HDR + 5-level Holographic Radiance Cascades GI + batched glowing particles.
    {
        // Re-upload clean scene into hdr_in so particles blend onto the base scene.
        PopulateDemoSceneTextures(device, hdr_in, em_in, kWidth, kHeight);
        fg.Reset();
        NextGenFxFrameParams agx{};
        agx.width = kWidth;
        agx.height = kHeight;
        agx.tonemap = TonemapOperator::AgX;
        agx.exposure = 1.35f;
        agx.contrast = 1.08f;
        agx.saturation = 1.12f;
        agx.gi_strength = 1.15f;
        agx.gi_emissive_gain = 2.4f;
        agx.vignette_intensity = 0.18f;
        agx.radiance_cascades = kRadianceCascadeLevels;
        agx.enable_particles = true;
        agx.particles = &particles;
        agx.external_hdr_scene = hdr_in;
        agx.external_emissive = em_in;
        agx.external_output_target = out_agx;
        const NextGenFxBuildResult built = fx.Build(fg, device, agx);
        CHECK(built.active_cascades == kRadianceCascadeLevels);
        CHECK(built.particle_quads_staged > 0u);
        (void)fg.Compile();
        CHECK(fg.Execute(device).pass_count >= 7u);
    }

    std::vector<byte> bypass_px;
    std::vector<byte> agx_px;
    REQUIRE(device.DownloadTextureRgba8(out_bypass, bypass_px));
    REQUIRE(device.DownloadTextureRgba8(out_agx, agx_px));
    REQUIRE(bypass_px.size() == static_cast<usize>(kWidth) * kHeight * 4u);
    REQUIRE(agx_px.size() == bypass_px.size());

    u64 diff_sum = 0u;
    for (usize i = 0u; i < bypass_px.size(); ++i) {
        const i32 d =
            static_cast<i32>(std::to_integer<u8>(agx_px[i])) - static_cast<i32>(std::to_integer<u8>(bypass_px[i]));
        diff_sum += static_cast<u64>(d < 0 ? -d : d);
    }
    CHECK(diff_sum > 100000u);

    if (const char* cap_dir = std::getenv("OPENBOF_FX_CAPTURE_DIR"); cap_dir != nullptr && cap_dir[0] != '\0') {
        const Str before_path = Str{cap_dir} + "/before_bypass.png";
        const Str after_path = Str{cap_dir} + "/after_agx_gi_particles.png";
        CHECK(SavePngRgba8(before_path.c_str(), kWidth, kHeight, MutByteSpan{bypass_px}));
        CHECK(SavePngRgba8(after_path.c_str(), kWidth, kHeight, MutByteSpan{agx_px}));
    }

    device.DestroyTexture(out_agx);
    device.DestroyTexture(out_bypass);
    device.DestroyTexture(em_in);
    device.DestroyTexture(hdr_in);
    fx.Shutdown(device);
}

} // namespace
