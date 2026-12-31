#include <engine/core/hash.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <utility>

namespace client {

using namespace rhi;
using namespace internal;

struct LightAoUniforms {
    Vec4 scene_info;
    Vec4 rc_grid_info;
    Vec4 strengths;
    Vec4 flags_env;
    Vec4 shadow_params;
    Vec4 occlusion_reveal;
    Vec4 battle_occlusion;
    Vec4 water_cloud_params;
    Vec4 continuity_params;
    Vec4 world_cam_anchor;
    Vec4 world_cam_basis;
    Vec4 depth_params;
    Vec4 cam_eye_fx;
    Vec4 cam_right_fy;
    Vec4 cam_up_near;
    Vec4 cam_fwd_far;
};

namespace {

struct BloomExtractUniforms {
    Vec4 threshold_texel;
};

struct BloomBlurUniforms {
    Vec4 step_scatter;
};

struct RcUniforms {
    Vec4 grid_info;
    Vec4 scene_info;
    Vec4 rc_params;
    Vec4 occluder_params;
};

struct Hd2dCompositeUniforms {
    Vec4 tonemap;
    Vec4 bloom_vignette;
    Vec4 fade_flash;
    Vec4 output_params;
    Vec4 hdr_params;
    Vec4 post_fx_params;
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
    TextureHandle tex3{};
    TextureHandle tex4{};
    TextureHandle tex5{};
    TextureHandle tex6{};
    SamplerHandle sampler{};
    SamplerHandle tex1_sampler{};
    SamplerHandle tex2_sampler{};
    SamplerHandle tex3_sampler{};
    SamplerHandle tex5_sampler{};
    SamplerHandle tex6_sampler{};
    ByteSpan uniform_bytes{};
    ByteSpan uniform1_bytes{};
    BufferHandle vertex_buffer{};
    Opt<Viewport> viewport{};
};

// Optional samplers bind to slots 1..6 in declaration order; unset per-slot samplers reuse `sampler`.
[[nodiscard]] bool BindOptionalPassSamplers(Device& device, CommandListHandle cmd, const FullscreenPassDesc& d) {
    const std::array<std::pair<TextureHandle, SamplerHandle>, 6> slots{{
        {d.tex1, d.tex1_sampler},
        {d.tex2, d.tex2_sampler},
        {d.tex3, d.tex3_sampler},
        {d.tex4, SamplerHandle{}},
        {d.tex5, d.tex5_sampler},
        {d.tex6, d.tex6_sampler},
    }};
    u32 slot = 1u;
    for (const auto& [tex, sampler] : slots) {
        if (tex && !device.CmdBindFragmentSampler(cmd, tex, sampler ? sampler : d.sampler, slot)) return false;
        ++slot;
    }
    return true;
}

[[nodiscard]] bool PushPassUniforms(Device& device, CommandListHandle cmd, const FullscreenPassDesc& d) {
    const bool ok0 = d.uniform_bytes.empty() || device.CmdPushFragmentUniform(cmd, 0u, d.uniform_bytes);
    return ok0 && (d.uniform1_bytes.empty() || device.CmdPushFragmentUniform(cmd, 1u, d.uniform1_bytes));
}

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
    const bool ok = device.CmdBindFragmentSampler(cmd, d.tex0, d.sampler, 0u) &&
                    BindOptionalPassSamplers(device, cmd, d) && PushPassUniforms(device, cmd, d);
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
    return static_cast<f32>(ResolveTonemapShaderOp(post_mode));
}

} // namespace

bool Renderer::Impl::RenderRadianceCascadesPass(CommandListHandle cmd, UVec2 extent) {
    constexpr f32 kRcDecay = 0.013f;
    constexpr f32 kRcOpaqueThresh = 0.995f;
    constexpr f32 kRcWallDepthThresh = 0.025f;
    constexpr f32 kRcEmitterThresh = 0.92f;
    constexpr u32 kRcWorkgroupSize = 8u;
    const f32 gw = static_cast<f32>(std::max(1u, rc_grid_size.x));
    const f32 gh = static_cast<f32>(std::max(1u, rc_grid_size.y));
    const f32 sw = static_cast<f32>(std::max(1u, extent.x));
    const f32 sh = static_cast<f32>(std::max(1u, extent.y));
    const f32 q_tier = static_cast<f32>(static_cast<u8>(post_config.radiance_cascades));
    const f32 spacing = std::max(2.0f, sw / gw);
    const f32 reach = std::clamp(spacing * (14.0f + q_tier * 8.0f) * world_lighting.light_reach_scale, 24.0f,
                                 std::max(sw, sh) * 0.75f);
    const f32 energy = (0.55f + 0.10f * q_tier) * world_lighting.light_intensity_scale;
    const RcUniforms rc_u{
        Vec4{gw, gh, 1.0f / gw, 1.0f / gh},
        Vec4{sw, sh, 1.0f / sw, 1.0f / sh},
        Vec4{spacing, energy, reach, kRcDecay},
        Vec4{kRcOpaqueThresh, kRcWallDepthThresh, kRcEmitterThresh, q_tier},
    };
    const std::array<StorageTextureBinding, 2> storage_out{{
        StorageTextureBinding{rc_c0, 0u, 0u, true},
        StorageTextureBinding{rc_c1, 0u, 0u, true},
    }};
    ComputePassDesc cpass{};
    cpass.debug_name = "light_rc";
    cpass.storage_textures = storage_out;
    if (!device.CmdBeginComputePass(cmd, cpass)) return false;
    device.CmdBindComputePipeline(cmd, rc_compute_pso);
    const bool ok = device.CmdBindComputeSampler(cmd, hdr_color, linear, 0u) &&
                    device.CmdBindComputeSampler(cmd, scene_receiver, nearest, 1u) &&
                    device.CmdPushComputeUniform(cmd, 0u, std::as_bytes(std::span{&rc_u, 1u}));
    if (ok) {
        const u32 gx = (rc_grid_size.x + kRcWorkgroupSize - 1u) / kRcWorkgroupSize;
        const u32 gy = (rc_grid_size.y + kRcWorkgroupSize - 1u) / kRcWorkgroupSize;
        device.CmdDispatch(cmd, gx, gy, 1u);
    }
    device.CmdEndComputePass(cmd);
    return ok;
}

Vec2 Renderer::Impl::ActiveCameraClipRange() const noexcept {
    constexpr f32 kFallbackNear = 0.5f;
    constexpr f32 kFallbackFar = 256.0f;
    if (!has_world_cam) return Vec2{kFallbackNear, kFallbackFar};
    const f32 cam_near = std::max(0.05f, active_world_cam.near_plane);
    return Vec2{cam_near, std::max(cam_near + 1.0f, active_world_cam.far_plane)};
}

bool Renderer::Impl::HasSampledSceneDepth() const noexcept {
    return depth_format == TextureFormat::D32Float && caps.supports_sampled_depth && device.Valid(depth);
}

LightAoUniforms Renderer::Impl::BuildLightAoUniforms(UVec2 extent, bool use_rc) const noexcept {
    const f32 sw = static_cast<f32>(std::max(1u, extent.x));
    const f32 sh = static_cast<f32>(std::max(1u, extent.y));
    const f32 gw = static_cast<f32>(std::max(1u, rc_grid_size.x));
    const f32 gh = static_cast<f32>(std::max(1u, rc_grid_size.y));
    const f32 day_factor = active_env.interior ? 0.0f : std::clamp(world_lighting.sun_intensity, 0.0f, 1.0f);
    const f32 local_blend = world_lighting.local_light_count > 0u ? 0.35f : 0.0f;
    const WorldCameraAnchor cam_anchor =
        has_world_cam ? BuildWorldCameraAnchor(active_world_cam.target, active_world_cam.right,
                                               active_world_cam.forward, active_world_cam.distance,
                                               active_world_cam.half_focal_x, active_world_cam.half_focal_y)
                      : WorldCameraAnchor{};
    const Vec2 sun_cast_2d = ProjectSunShadow(world_lighting.sun_direction, cam_anchor);
    const auto sources = static_cast<u32>(!shadow_draws.empty()) | (static_cast<u32>(legacy_contacts) << 1u);
    const Vec2 clip = ActiveCameraClipRange();
    const f32 depth_mode = has_world_cam ? (HasSampledSceneDepth() ? 2.0f : 1.0f) : 0.0f;
    const Vec4 anchor_xz = cam_anchor.valid ? Vec4{cam_anchor.world_xz, cam_anchor.world_span} : Vec4{0.0f};
    return LightAoUniforms{
        Vec4{sw, sh, 1.0f / sw, 1.0f / sh},
        Vec4{gw, gh, 1.0f / gw, 1.0f / gh},
        Vec4{world_lighting.gi_strength, world_lighting.ao_strength, world_lighting.shadow_strength,
             world_lighting.contact_strength},
        Vec4{static_cast<f32>(world_lighting.light_flags), day_factor, local_blend, use_rc ? 1.0f : 0.0f},
        Vec4{sun_cast_2d.x, sun_cast_2d.y, world_lighting.shadow_strength_scale, world_lighting.base_light_scale},
        Vec4{static_cast<f32>(static_cast<u8>(active_occlusion_reveal.mode)), active_occlusion_reveal.wall_opacity,
             active_occlusion_reveal.rim_intensity, active_occlusion_reveal.edge_softness},
        Vec4{active_is_battle ? 1.0f : 0.0f, static_cast<f32>(active_actor_focus_side), active_actor_focus_uv.x,
             active_actor_focus_uv.y},
        Vec4{world_lighting.anim_time_sec, world_lighting.weather.water_ripple_strength,
             world_lighting.weather.overcast, world_lighting.weather.wetness},
        Vec4{world_lighting.continuity_ambient_scale, world_lighting.continuity_shadow_opacity,
             world_lighting.continuity_water_intensity, world_lighting.continuity_grade_strength},
        anchor_xz,
        Vec4{cam_anchor.right_xz.x, cam_anchor.right_xz.y, cam_anchor.forward_xz.x, cam_anchor.forward_xz.y},
        Vec4{clip.x, clip.y, depth_mode, static_cast<f32>(sources)},
        Vec4{active_world_cam.eye, active_world_cam.focal_x},
        Vec4{active_world_cam.right, active_world_cam.focal_y},
        Vec4{active_world_cam.up, clip.x},
        Vec4{active_world_cam.forward, clip.y},
    };
}

bool Renderer::Impl::RenderLightingAoShadowPass(CommandListHandle cmd, UVec2 extent, bool use_rc) {
    const LightAoUniforms light_u = BuildLightAoUniforms(extent, use_rc);
    const TextureHandle receiver_tex = scene_receiver ? scene_receiver : black_tex;
    const TextureHandle atlas_tex = (shadow_atlas_has_casters && device.Valid(shadow_atlas)) ? shadow_atlas : black_tex;
    const TextureHandle depth_tex = HasSampledSceneDepth() ? depth : black_tex;
    return RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "light_ao_shadow",
                                                .target = hdr_lit,
                                                .pipeline = ao_shadow_pso,
                                                .tex0 = hdr_color,
                                                .tex1 = receiver_tex,
                                                .tex2 = use_rc ? rc_c0 : black_tex,
                                                .tex3 = use_rc ? rc_c1 : black_tex,
                                                .tex4 = shadow_draws.empty() ? black_tex : shadow_mask,
                                                .tex5 = atlas_tex,
                                                .tex6 = depth_tex,
                                                .sampler = linear,
                                                .tex1_sampler = nearest,
                                                .tex2_sampler = linear,
                                                .tex3_sampler = linear,
                                                .tex5_sampler = nearest,
                                                .tex6_sampler = nearest,
                                                .uniform_bytes = std::as_bytes(std::span{&light_u, 1u}),
                                                .uniform1_bytes = std::as_bytes(std::span{&shadow_cascade_ubo, 1u})});
}

bool Renderer::Impl::RenderBloomPasses(CommandListHandle cmd, TextureHandle source_hdr) {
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
                                                .tex0 = source_hdr,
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

bool Renderer::Impl::RenderCompositePass(CommandListHandle cmd, TextureHandle target, TextureHandle source_hdr,
                                         bool use_bloom, const Hd2dPassPlan& post_plan) {
    f32 cas_sharpness = 0.0f;
    f32 dof_max_blur_px = 0.0f;
    f32 dof_focus_y = kDefaultDofFocusCenterY;
    f32 dof_band_half = kDefaultDofBandHalfHeight;
    f32 dof_falloff = kDefaultDofFalloffWidth;
    f32 vig_intensity = 0.0f;
    f32 vig_roundness = post_config.vignette.roundness;
    f32 vig_smoothness = post_config.vignette.smoothness;
    for (const Hd2dPassDesc& p : post_plan.passes) {
        if (p.kind == Hd2dPassKind::CasSharpen) {
            cas_sharpness = p.param0;
        } else if (p.kind == Hd2dPassKind::TiltShiftDof) {
            dof_focus_y = p.param0;
            dof_band_half = p.param1;
            dof_falloff = p.param2;
            dof_max_blur_px = p.param3;
        } else if (p.kind == Hd2dPassKind::Vignette) {
            vig_intensity = p.param0;
            vig_roundness = p.param1;
            vig_smoothness = p.param2;
        }
    }
    const f32 total_exposure_ev =
        post_config.tonemap.exposure_ev + (continuity_active ? continuity_snapshot.exposure_ev : 0.0f);
    const f32 grade_strength = continuity_active ? std::clamp(continuity_snapshot.grade_strength, 0.0f, 1.0f) : 1.0f;
    Vec4 fade_flash{0.0f, 0.0f, 0.0f, 0.0f};
    ImpactPulse peak_pulse{};
    if (visual_fx.QueryPeakImpactPulse(peak_pulse) && peak_pulse.current_intensity > 0.001f) {
        const Vec3 pulse_srgb = UnpackRgb24(peak_pulse.color_rgb);
        fade_flash = Vec4{pulse_srgb, std::clamp(peak_pulse.current_intensity * 0.20f, 0.0f, 0.15f)};
    }
    const Hd2dCompositeUniforms comp_u{
        Vec4{std::exp2(total_exposure_ev), post_config.tonemap.contrast, post_config.tonemap.saturation,
             ResolveTonemapOp(active_env.tonemap, post_config.tonemap.mode)},
        Vec4{use_bloom ? post_config.bloom.intensity : 0.0f, vig_intensity, vig_roundness, vig_smoothness},
        fade_flash,
        Vec4{NeedsShaderSrgbEncode(swapchain_format) ? 1.0f : 0.0f, static_cast<f32>(post_config.color_grade),
             static_cast<f32>(post_config.hdr_mode), std::clamp(compare_split_x, 0.0f, 1.0f)},
        Vec4{post_config.hdr_peak_nits, post_config.hdr_paper_white_nits, cas_sharpness, dof_max_blur_px},
        Vec4{dof_focus_y, dof_band_half, dof_falloff, grade_strength},
    };
    const TextureHandle receiver_tex = scene_receiver ? scene_receiver : black_tex;
    return RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "hd2d_composite",
                                                .target = target,
                                                .cycle_target = false,
                                                .pipeline = composite_pso,
                                                .tex0 = source_hdr,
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
                                                .sampler = filter == PresentationFilter::Nearest ? nearest : linear,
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
    key = HashPod(key, post_config.precise_geometry);
    key = HashPod(key, post_config.modern_lighting);
    key = HashPod(key, post_config.modern_shadows);
    key = HashPod(key, post_config.hide_painted_shadows);
    key = HashPod(key, post_config.color_grade);
    key = HashPod(key, post_config.hdr_mode);
    key = HashPod(key, post_config.base_light_scale);
    key = HashPod(key, post_config.light_intensity_scale);
    key = HashPod(key, post_config.light_reach_scale);
    key = HashPod(key, post_config.shadow_strength_scale);
    key = HashPod(key, compare_split_x);
    key = HashPod(key, active_occlusion_reveal);
    key = HashPod(key, active_is_battle);
    key = HashPod(key, active_actor_focus_uv);
    key = HashPod(key, continuity_active);
    if (continuity_active) key = HashPod(key, continuity_snapshot);
    key = HashPod(key, active_area_id);
    key = HashPod(key, sprite_extensions.PackCount());
    key = HashPod(key, has_draw_meta);
    key = HashPod(key, draw_meta_hash);
    key = HashPod(key, has_world_cam);
    if (has_world_cam) key = HashPod(key, active_world_cam);
    key = HashPod(key, scene.local_lights.count);
    key = HashSpanPod(key, Span<const Vec4>{scene.local_lights.pos_radius});
    key = HashSpanPod(key, Span<const Vec4>{scene.local_lights.color_intensity});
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
    if (scene.last_camera_delta_norm.x != 0.0f || scene.last_camera_delta_norm.y != 0.0f) {
        weather_particles.ApplyCameraParallax(scene.last_camera_delta_norm.x, scene.last_camera_delta_norm.y);
        scene.last_camera_delta_norm = Vec2{0.0f};
    }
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
