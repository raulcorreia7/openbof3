#include <engine/core/hash.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>

namespace client {

using namespace rhi;
using namespace internal;

namespace {

struct BloomExtractUniforms {
    Vec4 threshold_texel;
};

struct BloomBlurUniforms {
    Vec4 step_scatter;
};

struct Hd2dCompositeUniforms {
    Vec4 tonemap;
    Vec4 bloom_vignette;
    Vec4 fade_flash;
    Vec4 output_params;
};

struct FullscreenPassDesc {
    cstr debug_name = "post_pass";
    TextureHandle target{};
    LoadOp load_op = LoadOp::DontCare;
    Vec4 clear_color{0.0f};
    bool cycle_target = true;
    PipelineHandle pipeline{};
    TextureHandle tex0{};
    TextureHandle tex1{};
    TextureHandle tex2{};
    SamplerHandle sampler{};
    SamplerHandle tex1_sampler{};
    SamplerHandle tex2_sampler{};
    ByteSpan uniform_bytes{};
    BufferHandle vertex_buffer{};
    Opt<Viewport> viewport{};
};

bool RunFullscreenPass(Device& device, CommandListHandle cmd, const FullscreenPassDesc& d) {
    const std::array<ColorAttachmentDesc, 1> attach{{
        ColorAttachmentDesc{d.target, d.load_op, StoreOp::Store, d.clear_color, d.cycle_target},
    }};
    RenderPassDesc pass{};
    pass.debug_name = d.debug_name;
    pass.color_attachments = attach;
    device.CmdBeginPass(cmd, pass);
    if (d.viewport.has_value()) device.CmdSetViewport(cmd, *d.viewport);
    device.CmdBindPipeline(cmd, d.pipeline);
    bool ok = device.CmdBindFragmentSampler(cmd, d.tex0, d.sampler, 0u);
    if (ok && d.tex1) {
        ok = device.CmdBindFragmentSampler(cmd, d.tex1, d.tex1_sampler ? d.tex1_sampler : d.sampler, 1u);
    }
    if (ok && d.tex2) {
        ok = device.CmdBindFragmentSampler(cmd, d.tex2, d.tex2_sampler ? d.tex2_sampler : d.sampler, 2u);
    }
    if (ok && !d.uniform_bytes.empty()) ok = device.CmdPushFragmentUniform(cmd, 0u, d.uniform_bytes);
    if (ok) {
        if (d.vertex_buffer) device.CmdBindVertexBuffer(cmd, d.vertex_buffer, 0u, 0u);
        device.CmdDraw(cmd, static_cast<u32>(core::kFullscreenTriangleVertexCount));
    }
    device.CmdEndPass(cmd);
    return ok;
}

constexpr u64 kHashCombineGolden = 0x9E3779B97F4A7C15ULL;
constexpr u32 kHashCombineShiftL = 6u;
constexpr u32 kHashCombineShiftR = 2u;
constexpr f32 kTonemapOpNeutral = 1.0f;
constexpr f32 kTonemapOpAgx = 2.0f;
constexpr f32 kTonemapOpAces = 3.0f;

template <typename T> [[nodiscard]] u64 HashPod(u64 seed, const T& value) noexcept {
    const u64 h = ankerl::unordered_dense::detail::hash_bytes(&value, sizeof(T));
    return seed ^ (h + kHashCombineGolden + (seed << kHashCombineShiftL) + (seed >> kHashCombineShiftR));
}

template <typename T> [[nodiscard]] u64 HashSpanPod(u64 seed, Span<const T> values) noexcept {
    if (values.empty()) return seed;
    const u64 h = ankerl::unordered_dense::detail::hash_bytes(values.data(), values.size() * sizeof(T));
    return seed ^ (h + kHashCombineGolden + (seed << kHashCombineShiftL) + (seed >> kHashCombineShiftR));
}

[[nodiscard]] bool HasMovingFx(const VisualFxSystem& fx, const WeatherParticlePool& pool) noexcept {
    return pool.ActiveCount() > 0u || fx.ActiveImpactPulseCount() > 0u;
}

[[nodiscard]] f32 ResolveTonemapOp(u8 env_tonemap, Hd2dTonemapMode post_mode) noexcept {
    if (env_tonemap != 0u) return static_cast<f32>(env_tonemap);
    if (post_mode == Hd2dTonemapMode::Agx) return kTonemapOpAgx;
    if (post_mode == Hd2dTonemapMode::Aces) return kTonemapOpAces;
    return kTonemapOpNeutral;
}

} // namespace

bool Renderer::Impl::RenderBloomPasses(CommandListHandle cmd) {
    constexpr f32 kBloomKnee = 0.5f;
    const f32 inv_w = 1.0f / static_cast<f32>(bloom_size.x);
    const f32 inv_h = 1.0f / static_cast<f32>(bloom_size.y);
    const BloomExtractUniforms ext_u{Vec4{std::exp2(post_config.bloom.threshold_ev), kBloomKnee, inv_w, inv_h}};
    const BloomBlurUniforms blur_h{Vec4{inv_w, 0.0f, post_config.bloom.scatter, 0.0f}};
    const BloomBlurUniforms blur_v{Vec4{0.0f, inv_h, post_config.bloom.scatter, 0.0f}};
    const TextureHandle receiver_tex = scene_receiver ? scene_receiver : black_tex;
    return RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "hd2d_bloom_extract",
                                                .target = bloom_a,
                                                .pipeline = bloom_extract_pso,
                                                .tex0 = hdr_color,
                                                .tex1 = receiver_tex,
                                                .sampler = linear,
                                                .tex1_sampler = nearest,
                                                .uniform_bytes = std::as_bytes(std::span{&ext_u, 1u})}) &&
           RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "hd2d_bloom_blur_h",
                                                .target = bloom_b,
                                                .pipeline = bloom_blur_pso,
                                                .tex0 = bloom_a,
                                                .sampler = linear,
                                                .uniform_bytes = std::as_bytes(std::span{&blur_h, 1u})}) &&
           RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "hd2d_bloom_blur_v",
                                                .target = bloom_a,
                                                .pipeline = bloom_blur_pso,
                                                .tex0 = bloom_b,
                                                .sampler = linear,
                                                .uniform_bytes = std::as_bytes(std::span{&blur_v, 1u})});
}

bool Renderer::Impl::RenderCompositePass(CommandListHandle cmd, TextureHandle target, bool use_bloom) {
    const Hd2dCompositeUniforms comp_u{
        Vec4{std::exp2(post_config.tonemap.exposure_ev), post_config.tonemap.contrast, post_config.tonemap.saturation,
             ResolveTonemapOp(active_env.tonemap, post_config.tonemap.mode)},
        Vec4{use_bloom ? post_config.bloom.intensity : 0.0f,
             post_config.vignette.enabled ? post_config.vignette.intensity : 0.0f, post_config.vignette.roundness,
             post_config.vignette.smoothness},
        Vec4{0.0f, 0.0f, 0.0f, 0.0f},
        Vec4{NeedsShaderSrgbEncode(swapchain_format) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f},
    };
    const TextureHandle receiver_tex = scene_receiver ? scene_receiver : black_tex;
    return RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "hd2d_composite",
                                                .target = target,
                                                .cycle_target = false,
                                                .pipeline = composite_pso,
                                                .tex0 = hdr_color,
                                                .tex1 = use_bloom ? bloom_a : black_tex,
                                                .tex2 = receiver_tex,
                                                .sampler = linear,
                                                .tex2_sampler = nearest,
                                                .uniform_bytes = std::as_bytes(std::span{&comp_u, 1u})});
}

bool Renderer::Impl::RenderPresentScalePass(CommandListHandle cmd, TextureHandle target, const ViewportPlan& plan) {
    if (!present_vb) return false;
    const Viewport vp{static_cast<f32>(plan.present_rect.x),
                      static_cast<f32>(plan.present_rect.y),
                      static_cast<f32>(std::max(1, plan.present_rect.w)),
                      static_cast<f32>(std::max(1, plan.present_rect.h)),
                      0.0f,
                      1.0f};
    return RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "present_scale",
                                                .target = target,
                                                .load_op = LoadOp::Clear,
                                                .clear_color = Vec4{0.0f, 0.0f, 0.0f, 1.0f},
                                                .cycle_target = false,
                                                .pipeline = present_target_pipeline,
                                                .tex0 = scene_color,
                                                .sampler = linear,
                                                .vertex_buffer = present_vb,
                                                .viewport = vp});
}

u64 Renderer::Impl::ComputeWorldSceneCacheKey(UVec2 rt_extent, Vec4 clear, bool run_hdr,
                                              bool use_bloom) const noexcept {
    u64 key = core::kFnv1a64OffsetBasis;
    key = HashPod(key, rt_extent);
    key = HashPod(key, swapchain_format);
    key = HashPod(key, shader_reload_count);
    key = HashPod(key, fx_epoch);
    key = HashPod(key, run_hdr);
    key = HashPod(key, use_bloom);
    key = HashPod(key, clear);
    key = HashPod(key, active_env);
    key = HashPod(key, post_config);
    key = HashPod(key, has_world_cam);
    if (has_world_cam) key = HashPod(key, active_world_cam);
    key = HashPod(key, scene.local_lights);
    key = HashPod(key, world_lighting.local_light_count);
    const usize light_count = std::min<usize>(world_lighting.local_light_count, world_lighting.local_lights.size());
    for (usize i = 0u; i < light_count; ++i) {
        const UnifiedLocalLight& l = world_lighting.local_lights[i];
        key = HashPod(key, l.screen_pos);
        key = HashPod(key, l.screen_radius);
        key = HashPod(key, l.linear_color);
        key = HashPod(key, l.intensity);
        key = HashPod(key, l.active);
    }
    key = HashPod(key, world_lighting.weather.wetness);
    key = HashPod(key, world_lighting.weather.fog_density);
    for (const ShadowCasterDesc& c : visual_fx.ShadowCasters()) {
        key = HashPod(key, c.active);
        if (!c.active) continue;
        key = HashPod(key, c.foot_pos);
        key = HashPod(key, c.radius);
        key = HashPod(key, c.height);
        key = HashPod(key, c.opacity);
    }
    for (const Batch& b : scene.batches) {
        if (b.count == 0u || b.layer >= kUiOverlayMinLayer) continue;
        key = HashPod(key, b.layer);
        key = HashPod(key, b.image.Packed());
        key = HashPod(key, b.brightmap.Packed());
        key = HashPod(key, b.start);
        key = HashPod(key, b.count);
        key = HashPod(key, b.blend);
        key = HashPod(key, b.use_static_vb);
        key = HashPod(key, b.indexed_quads);
        if (b.retained_draw_idx != kInvalidRetainedDraw && b.retained_draw_idx < scene.retained_draws.size()) {
            const RetainedDrawItem& item = scene.retained_draws[b.retained_draw_idx];
            key = HashPod(key, item.mesh_handle);
            key = HashPod(key, item.uv_scale);
            key = HashPod(key, item.model);
        } else if (b.use_static_vb && b.start + b.count <= scene.static_vertices.size()) {
            key = HashSpanPod(key, Span<const Vertex>{scene.static_vertices.data() + b.start, b.count});
        } else if (b.indexed_quads && b.start + b.count <= scene.quad_vertices.size()) {
            key = HashSpanPod(key, Span<const Vertex>{scene.quad_vertices.data() + b.start, b.count});
        } else if (b.start + b.count <= scene.vertices.size()) {
            key = HashSpanPod(key, Span<const Vertex>{scene.vertices.data() + b.start, b.count});
        }
    }
    return key;
}

bool Renderer::Impl::RenderHdrCached(CommandListHandle cmd, TextureHandle target, UVec2 extent,
                                     const ViewportPlan& plan, Vec4 clear) {
    const UVec2 rt_extent = plan.uses_offscreen_target ? plan.render_extent : extent;
    const bool use_bloom = post_config.bloom.enabled && device.Valid(bloom_extract_pso) && device.Valid(bloom_blur_pso);
    if (!EnsureSceneColor(rt_extent) || !EnsureDepth(rt_extent)) {
        RetireOffscreenTargets();
        (void)device.Submit(cmd);
        return false;
    }
    const bool moving_fx = HasMovingFx(visual_fx, weather_particles);
    const u64 cache_key = moving_fx ? 0u : ComputeWorldSceneCacheKey(rt_extent, clear, true, use_bloom);
    const bool can_reuse = !moving_fx && scene_color_cache_valid && scene_color_cache_hdr &&
                           scene_color_cache_bloom == use_bloom && scene_color_cache_key == cache_key;
    bool ok = true;
    if (can_reuse) {
        ++scene_color_cache_hits;
    } else {
        ok = RenderWorldHdToTarget(cmd, scene_color, rt_extent, clear, use_bloom);
        scene_color_cache_valid = ok && !moving_fx;
        scene_color_cache_hdr = true;
        scene_color_cache_bloom = use_bloom;
        scene_color_cache_key = cache_key;
        ++scene_color_cache_misses;
    }
    if (ok) ok = RenderPresentScalePass(cmd, target, plan);
    if (ok) ok = RenderUiOverlayPass(cmd, target, extent, plan.present_rect, clear);
    const auto stats = device.Submit(cmd);
    return ok && stats.pass_count > 0u;
}

bool Renderer::Impl::Render(CommandListHandle cmd, TextureHandle target, UVec2 extent, const ViewportPlan& plan,
                            Vec4 clear) {
    const bool single_present_image = (scene.batches.size() == 1u && scene.batches.front().present_image);
    const bool use_bloom = post_config.bloom.enabled && device.Valid(bloom_extract_pso) && device.Valid(bloom_blur_pso);
    const UVec2 rt_extent = plan.uses_offscreen_target ? plan.render_extent : extent;
    const bool run_hdr =
        hd_post_active && !scene.Empty() && !single_present_image && EnsureHdrTargets(rt_extent, use_bloom);
    if (run_hdr) return RenderHdrCached(cmd, target, extent, plan, clear);

    const bool direct_fast_path =
        single_present_image || (!plan.uses_offscreen_target && filter == PresentationFilter::Nearest);
    if (direct_fast_path) {
        if (!EnsureDepth(extent)) {
            RetireOffscreenTargets();
            (void)device.Submit(cmd);
            return false;
        }
        const bool ok = RenderLdrScenePass(cmd, target, extent, plan.present_rect, clear);
        const auto stats = device.Submit(cmd);
        return ok && stats.pass_count > 0u && (scene.Empty() || stats.draw_calls > 0u);
    }

    if (!EnsureSceneColor(rt_extent) || !EnsureDepth(rt_extent)) {
        RetireOffscreenTargets();
        (void)device.Submit(cmd);
        return false;
    }
    const DisplayRectPx rt_rect{0, 0, static_cast<i32>(rt_extent.x), static_cast<i32>(rt_extent.y)};
    bool ok = RenderLdrScenePass(cmd, scene_color, rt_extent, rt_rect, clear);
    InvalidateSceneColorCache();
    if (ok) ok = RenderPresentScalePass(cmd, target, plan);
    const auto stats = device.Submit(cmd);
    return ok && stats.pass_count > 0u;
}

} // namespace client
