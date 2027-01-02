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
    Vec4 palette_balance;
};

namespace {

struct RcUniforms {
    Vec4 grid_info;
    Vec4 scene_info;
    Vec4 rc_params;
    Vec4 occluder_params;
    Vec4 palette_balance;
};

struct Hd2dCompositeUniforms {
    Vec4 tonemap;
    Vec4 bloom_vignette;
    Vec4 fade_flash;
    Vec4 output_params;
    Vec4 hdr_params;
    Vec4 post_fx_params;
    Vec4 bloom_threshold;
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
    Opt<ScissorRect> scissor{};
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
    if (d.scissor.has_value()) (void)device.CmdSetScissor(cmd, *d.scissor);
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

[[nodiscard]] u64 HashWorldBatches(u64 key, const Scene& scene) noexcept {
    for (const Batch& b : scene.batches) {
        if (b.count == 0u || b.layer >= kUiOverlayMinLayer) continue;
        key = HashPod(key, b.layer);
        key = HashPod(key, b.image.Packed());
        key = HashPod(key, b.brightmap.Packed());
        key = HashPod(key, b.start);
        key = HashPod(key, b.count);
        key = HashPod(key, b.blend);
        key = HashPod(key, b.depth_write);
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

// Only direct presentation requires a draw for a nonempty scene. A cached world can be reused.
[[nodiscard]] bool SubmitFrame(Device& device, CommandListHandle cmd, bool ok, const Scene* direct_scene = nullptr) {
    const auto stats = device.Submit(cmd);
    return ok && stats.pass_count > 0u && (!direct_scene || direct_scene->Empty() || stats.draw_calls > 0u);
}

[[nodiscard]] bool HasMovingFx(const VisualFxSystem& fx, const WeatherParticlePool& pool,
                               const aura::AuraPresentationTracker& auras, const Hd2dPostConfig& config) noexcept {
    if (pool.ActiveCount() > 0u || fx.ActiveImpactPulseCount() > 0u || fx.HasTimedLocalLights()) return true;
    if (config.reduced_motion || config.flash_reduction) return false;
    // Sampled poses already participate in the cache key. Only legacy rows advance on render time.
    for (usize i = 0u; i < auras.ActiveCount(); ++i) {
        if (auras.Slot(i).sample.instance == 0u) return true;
    }
    return false;
}

[[nodiscard]] f32 ResolveTonemapOp(u8 env_tonemap, Hd2dTonemapMode post_mode) noexcept {
    return static_cast<f32>(ResolveEnvTonemapShaderOp(env_tonemap, post_mode));
}

[[nodiscard]] f32 LinearizeAuraDepth(f32 hw_depth, Vec2 clip) noexcept {
    const f32 near_p = std::max(clip.x, 0.05f);
    const f32 far_p = std::max(clip.y, near_p + 1.0f);
    const f32 denom = std::max(far_p - std::clamp(hw_depth, 0.0f, 1.0f) * (far_p - near_p), 1e-4f);
    return (near_p * far_p) / denom;
}

[[nodiscard]] ScissorRect ComputeAuraUnionScissor(const aura::AuraPresentationTracker& tracker,
                                                  UVec2 logical_ext) noexcept {
    f32 min_x = static_cast<f32>(logical_ext.x);
    f32 min_y = static_cast<f32>(logical_ext.y);
    f32 max_x = 0.0f;
    f32 max_y = 0.0f;
    for (usize i = 0u; i < tracker.ActiveCount(); ++i) {
        const auto& s = tracker.Slot(i);
        if (!s.active || !s.visible_this_frame || s.bounds_px.z <= s.bounds_px.x) continue;
        min_x = std::min(min_x, s.bounds_px.x - aura::kAuraReachLogicalPx);
        min_y = std::min(min_y, s.bounds_px.y - aura::kAuraReachLogicalPx);
        max_x = std::max(max_x, s.bounds_px.z + aura::kAuraReachLogicalPx);
        max_y = std::max(max_y, s.bounds_px.w + aura::kAuraReachLogicalPx);
    }
    const i32 x0 = std::clamp<i32>(static_cast<i32>(std::floor(min_x)), 0, static_cast<i32>(logical_ext.x));
    const i32 y0 = std::clamp<i32>(static_cast<i32>(std::floor(min_y)), 0, static_cast<i32>(logical_ext.y));
    const i32 x1 = std::clamp<i32>(static_cast<i32>(std::ceil(max_x)), x0, static_cast<i32>(logical_ext.x));
    const i32 y1 = std::clamp<i32>(static_cast<i32>(std::ceil(max_y)), y0, static_cast<i32>(logical_ext.y));
    if (x1 <= x0 || y1 <= y0) return ScissorRect{0, 0, logical_ext.x, logical_ext.y};
    return ScissorRect{x0, y0, static_cast<u32>(x1 - x0), static_cast<u32>(y1 - y0)};
}

[[nodiscard]] ScissorRect ScaleScissorToLogical(const ScissorRect& src, UVec2 rt_ext, UVec2 logical_ext) noexcept {
    const f32 sx = static_cast<f32>(logical_ext.x) / static_cast<f32>(std::max(1u, rt_ext.x));
    const f32 sy = static_cast<f32>(logical_ext.y) / static_cast<f32>(std::max(1u, rt_ext.y));
    const i32 x0 =
        std::clamp<i32>(static_cast<i32>(std::floor(static_cast<f32>(src.x) * sx)), 0, static_cast<i32>(logical_ext.x));
    const i32 y0 =
        std::clamp<i32>(static_cast<i32>(std::floor(static_cast<f32>(src.y) * sy)), 0, static_cast<i32>(logical_ext.y));
    const i32 x1 =
        std::clamp<i32>(static_cast<i32>(std::ceil(static_cast<f32>(src.x + static_cast<i32>(src.width)) * sx)), x0,
                        static_cast<i32>(logical_ext.x));
    const i32 y1 =
        std::clamp<i32>(static_cast<i32>(std::ceil(static_cast<f32>(src.y + static_cast<i32>(src.height)) * sy)), y0,
                        static_cast<i32>(logical_ext.y));
    return ScissorRect{x0, y0, static_cast<u32>(std::max(0, x1 - x0)), static_cast<u32>(std::max(0, y1 - y0))};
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
        Vec4{kRcOpaqueThresh, kRcWallDepthThresh, kRcEmitterThresh,
             (world_lighting.light_flags & kLightFlagPaletteBlend) != 0u ? 1.0f : 0.0f},
        Vec4{world_lighting.palette_balance, 0.0f},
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
    f32 depth_mode = 0.0f;
    if (has_world_cam) depth_mode = HasSampledSceneDepth() ? 2.0f : 1.0f;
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
        Vec4{world_lighting.palette_balance, 0.0f},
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

namespace {

[[nodiscard]] aura::AuraSeedBgUniforms BuildAuraSeedBgUniforms(const aura::AuraPresentationTracker& tracker,
                                                               UVec2 logical_ext, Vec2 clip,
                                                               bool has_world_cam) noexcept {
    const f32 lw = static_cast<f32>(std::max(1u, logical_ext.x));
    const f32 lh = static_cast<f32>(std::max(1u, logical_ext.y));
    aura::AuraSeedBgUniforms bg_u{};
    bg_u.logical_size_inv = Vec4{lw, lh, 1.0f / lw, 1.0f / lh};
    bg_u.depth_params = Vec4{clip.x, clip.y, has_world_cam ? 1.0f : 0.0f, static_cast<f32>(tracker.ActiveCount())};
    for (usize i = 0u; i < tracker.ActiveCount(); ++i) {
        const auto& s = tracker.Slot(i);
        const f32 lin_z = (has_world_cam && s.hw_depth > 0.0005f) ? LinearizeAuraDepth(s.hw_depth, clip) : s.view_z;
        bg_u.owner_depth_foot[i] = Vec4{s.foot_x_norm * lw, s.support_y_norm * lh, s.hw_depth, lin_z};
        bg_u.owner_bounds[i] =
            Vec4{s.bounds_px.x - aura::kAuraReachLogicalPx, s.bounds_px.y - aura::kAuraReachLogicalPx,
                 s.bounds_px.z + aura::kAuraReachLogicalPx, s.bounds_px.w + aura::kAuraReachLogicalPx};
    }
    return bg_u;
}

struct AuraSeedPass {
    Device& device;
    CommandListHandle cmd;
    TextureHandle receiver;
    SamplerHandle nearest;
    SamplerHandle nearest_repeat;
    UVec2 rt_extent;
    UVec2 logical_ext;
    aura::AuraSeedBgUniforms background;

    [[nodiscard]] ScissorRect FullScissor() const noexcept { return {0, 0, logical_ext.x, logical_ext.y}; }

    [[nodiscard]] bool DrawBackground(PipelineHandle pipeline) const {
        const auto& size = background.logical_size_inv;
        device.CmdSetViewport(cmd, Viewport{0.0f, 0.0f, size.x, size.y, 0.0f, 1.0f});
        if (!device.CmdSetScissor(cmd, FullScissor())) return false;
        device.CmdBindPipeline(cmd, pipeline);
        if (!device.CmdBindFragmentSampler(cmd, receiver, nearest, 0u) ||
            !device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&background, 1u}))) {
            return false;
        }
        device.CmdDraw(cmd, static_cast<u32>(core::kFullscreenTriangleVertexCount));
        return true;
    }

    [[nodiscard]] bool BindActor(const Batch& batch, u32 row, f32 support_norm) const noexcept {
        const auto& size = background.logical_size_inv;
        const aura::AuraSeedActorUniforms actor_u{
            Vec4{support_norm * size.y, static_cast<f32>(row + 1u), size.z, size.w},
        };
        const ScissorRect sc =
            batch.has_scissor ? ScaleScissorToLogical(batch.scissor, rt_extent, logical_ext) : FullScissor();
        const SamplerHandle sampler = batch.use_repeat_sampler ? nearest_repeat : nearest;
        return device.CmdSetScissor(cmd, sc) && device.CmdBindFragmentSampler(cmd, batch.image, sampler, 0u) &&
               device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&actor_u, 1u}));
    }
};

[[nodiscard]] bool DrawAuraSeedActorPass(const AuraSeedPass& pass, PipelineHandle pipeline,
                                         const aura::AuraPresentationTracker& tracker, const auto& draws,
                                         const auto& issue_draw) noexcept {
    if (draws.empty()) return true;
    pass.device.CmdBindPipeline(pass.cmd, pipeline);
    if (!pass.device.CmdBindFragmentSampler(pass.cmd, pass.receiver, pass.nearest, 1u)) return false;
    BufferHandle bound_ib{};
    for (const auto& draw : draws) {
        if (draw.row >= tracker.ActiveCount() || !draw.batch.image) continue;
        const auto& slot = tracker.Slot(draw.row);
        const f32 support_norm = draw.support_y_norm > 0.0f ? draw.support_y_norm : slot.support_y_norm;
        if (!pass.BindActor(draw.batch, draw.row, support_norm) || !issue_draw(draw.batch, bound_ib)) return false;
    }
    return true;
}

} // namespace

bool Renderer::Impl::RenderAuraSeedPass(CommandListHandle cmd, TextureHandle target, UVec2 rt_extent,
                                        UVec2 logical_ext) {
    if (!device.Valid(target) || !device.Valid(aura_seed_bg_pso) || !device.Valid(aura_seed_actor_pso)) return false;
    const AuraSeedPass seed{
        .device = device,
        .cmd = cmd,
        .receiver = scene_receiver ? scene_receiver : black_tex,
        .nearest = nearest,
        .nearest_repeat = nearest_repeat,
        .rt_extent = rt_extent,
        .logical_ext = logical_ext,
        .background = BuildAuraSeedBgUniforms(aura_tracker, logical_ext, ActiveCameraClipRange(), has_world_cam),
    };

    const std::array<ColorAttachmentDesc, 1> attach{{
        ColorAttachmentDesc{target, LoadOp::Clear, StoreOp::Store, Vec4{0.0f}, true},
    }};
    RenderPassDesc pass{};
    pass.debug_name = "aura_seed";
    pass.color_attachments = attach;
    device.CmdBeginPass(cmd, pass);
    const bool ok =
        seed.DrawBackground(aura_seed_bg_pso) &&
        DrawAuraSeedActorPass(seed, aura_seed_actor_pso, aura_tracker, aura_seed_draws,
                              [this, cmd](const Batch& b, BufferHandle& ib) { return IssueBatchDraw(cmd, b, ib); });
    device.CmdEndPass(cmd);
    return ok;
}

bool Renderer::Impl::RenderAuraFieldPass(CommandListHandle cmd, TextureHandle target, TextureHandle source0,
                                         TextureHandle row_pass, UVec2 logical_ext, bool vertical) {
    if (!device.Valid(target) || !device.Valid(source0) || !device.Valid(row_pass) || !device.Valid(aura_field_pso)) {
        return false;
    }
    const aura::AuraFieldUniforms prop_u{
        static_cast<i32>(logical_ext.x),
        static_cast<i32>(logical_ext.y),
        vertical ? 1 : 0,
        0,
    };
    const ScissorRect tile = ComputeAuraUnionScissor(aura_tracker, logical_ext);
    const Viewport vp{0.0f, 0.0f, static_cast<f32>(logical_ext.x), static_cast<f32>(logical_ext.y), 0.0f, 1.0f};
    return RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = vertical ? "aura_field_v" : "aura_field_h",
                                                .target = target,
                                                .load_op = LoadOp::Clear,
                                                .clear_color = Vec4{0.0f},
                                                .cycle_target = true,
                                                .pipeline = aura_field_pso,
                                                .tex0 = source0,
                                                .tex1 = row_pass,
                                                .sampler = nearest,
                                                .tex1_sampler = nearest,
                                                .uniform_bytes = std::as_bytes(std::span{&prop_u, 1u}),
                                                .viewport = vp,
                                                .scissor = tile});
}

bool Renderer::Impl::RenderAuraResolvePass(CommandListHandle cmd, TextureHandle target, TextureHandle field_tex,
                                           TextureHandle seed_tex, TextureHandle lit_tex, UVec2 logical_ext) {
    if (!device.Valid(target) || !device.Valid(field_tex) || !device.Valid(seed_tex) ||
        !device.Valid(aura_resolve_pso)) {
        return false;
    }
    const f32 lw = static_cast<f32>(std::max(1u, logical_ext.x));
    const f32 lh = static_cast<f32>(std::max(1u, logical_ext.y));
    aura::AuraResolveUniforms res_u{};
    res_u.lighting_budget = gfx::DefaultLightingBudget();
    constexpr f32 kBattleAccentCap = 0.14f;
    constexpr f32 kWorldAccentCap = 0.12f;
    constexpr f32 kBattleAdditiveLimit = 0.10f;
    constexpr f32 kWorldAdditiveLimit = 0.12f;
    res_u.lighting_budget.spell_accent_cap = active_is_battle ? kBattleAccentCap : kWorldAccentCap;
    res_u.lighting_budget.battle_additive_limit = kBattleAdditiveLimit;
    res_u.lighting_budget.world_additive_limit = kWorldAdditiveLimit;
    const bool muted = post_config.reduced_motion || post_config.flash_reduction;
    res_u.aura_style.effect_level = EffectIntensityScale(post_config.status_aura_fx);
    res_u.aura_style.anim_time = aura_tracker.ClockSec();
    res_u.aura_style.scene_fade = 1.0f;
    res_u.aura_style.aura_flags = (muted ? gfx::kAuraFlagMuted : 0u) | (has_world_cam ? gfx::kAuraFlagDepthValid : 0u);
    res_u.resolve_params = {lw, lh, static_cast<f32>(aura_tracker.ActiveCount()), active_is_battle ? 1.0f : 0.0f};

    for (usize i = 0u; i < aura_tracker.ActiveCount(); ++i) {
        const auto& s = aura_tracker.Slot(i);
        res_u.tailored_rows[i] = aura::PackTailoredAuraRow(s.sample, muted);
        const Vec3 lin_col = aura::Rgb24ToLinear(s.rgb24);
        const f32 fx = s.foot_x_norm * lw;
        const f32 fy = s.support_y_norm * lh;
        res_u.combatants[i].anchor_pos = {fx, fy, static_cast<f32>(s.kind), s.intensity};
        res_u.combatants[i].anchor_col = {lin_col.x, lin_col.y, lin_col.z, s.secondary_strength};
        res_u.combatants[i].foot_xy_view_z_team_sign = {fx, fy, s.view_z, s.is_enemy ? -1.0f : 1.0f};
        res_u.aura_meta[i] = {s.body_height_px, s.clearance_px, s.phase_rad, s.envelope};
        constexpr usize kDepthLanes = 4u;
        res_u.owner_hw_depth[i / kDepthLanes][i % kDepthLanes] = s.hw_depth;
    }

    const TextureHandle receiver_tex = scene_receiver ? scene_receiver : black_tex;
    const ScissorRect tile = ComputeAuraUnionScissor(aura_tracker, logical_ext);
    const Viewport vp{0.0f, 0.0f, lw, lh, 0.0f, 1.0f};
    return RunFullscreenPass(device, cmd,
                             FullscreenPassDesc{.debug_name = "aura_resolve",
                                                .target = target,
                                                .load_op = LoadOp::Clear,
                                                .clear_color = Vec4{0.0f},
                                                .cycle_target = true,
                                                .pipeline = aura_resolve_pso,
                                                .tex0 = field_tex,
                                                .tex1 = seed_tex,
                                                .tex2 = receiver_tex,
                                                .tex3 = lit_tex ? lit_tex : black_tex,
                                                .sampler = nearest,
                                                .tex1_sampler = nearest,
                                                .tex2_sampler = nearest,
                                                .tex3_sampler = nearest,
                                                .uniform_bytes = std::as_bytes(std::span{&res_u, 1u}),
                                                .viewport = vp,
                                                .scissor = tile});
}

namespace {

[[nodiscard]] FGResourceHandle BuildBloomPyramid(UVec2 size, FGResourceHandle current, const BloomConfig& config,
                                                 const auto& schedule) {
    const f32 scatter = config.scatter;
    std::array<FGResourceHandle, kMaxBloomMipCount> levels{};
    std::array<UVec2, kMaxBloomMipCount> sizes{};
    const auto horizontal = schedule("hd2d_bloom_blur_h", size, current, FGResourceHandle{},
                                     {1.0f / static_cast<f32>(size.x), 0.0f, scatter, 0.0f});
    current = schedule("hd2d_bloom_blur_v", size, horizontal, FGResourceHandle{},
                       {0.0f, 1.0f / static_cast<f32>(size.y), scatter, 0.0f});
    levels[0] = current;
    sizes[0] = size;
    u32 count = 1u;
    while (count < config.mip_count && size != UVec2{1u}) {
        const Vec2 step = Vec2{1.0f} / Vec2{size};
        size = (size + UVec2{1u}) / 2u;
        current = schedule("hd2d_bloom_down", size, current, FGResourceHandle{}, {step, scatter, -1.0f});
        levels[count] = current;
        sizes[count++] = size;
    }
    constexpr f32 kBaseBlend = 0.32f;
    constexpr f32 kScatterBlend = 0.16f;
    const f32 blend = kBaseBlend + kScatterBlend * scatter;
    while (count > 1u) {
        const Vec2 step = Vec2{1.0f} / Vec2{sizes[--count]};
        current = schedule("hd2d_bloom_up", sizes[count - 1u], current, levels[count - 1u], {step, scatter, blend});
    }
    return current;
}

} // namespace

FGResourceHandle Renderer::Impl::ScheduleBloomPasses(UVec2 extent, FGResourceHandle source, FGResourceHandle receiver,
                                                     bool* ok) {
    auto& graph = post_frame_graph;
    const auto schedule = [&](cstr name, UVec2 size, FGResourceHandle src, FGResourceHandle base, Vec4 params,
                              bool extract = false) {
        const auto dst = graph.CreateTexture({size.x, size.y, 1u, SelectHdrTargetFormat(caps), name, true, true});
        const auto pass = graph.AllocCallback(
            [this, name, src, base, dst, params, extract, ok](Device& dev, CommandListHandle cmd) noexcept {
                if (!*ok) return;
                const auto target = post_frame_graph.PhysicalTexture(dst);
                const auto input = post_frame_graph.PhysicalTexture(src);
                const auto aux = base.Valid() ? post_frame_graph.PhysicalTexture(base) : black_tex;
                *ok = dev.Valid(target) && dev.Valid(input) && dev.Valid(aux) &&
                      RunFullscreenPass(dev, cmd,
                                        {
                                            .debug_name = name,
                                            .target = target,
                                            .pipeline = extract ? bloom_extract_pso : bloom_blur_pso,
                                            .tex0 = input,
                                            .tex1 = aux,
                                            .sampler = linear,
                                            .tex1_sampler = nearest,
                                            .uniform_bytes = std::as_bytes(std::span{&params, 1u}),
                                        });
            });
        if (base.Valid()) {
            graph.AddPass(name, {{src, FGAccess::Read}, {base, FGAccess::Read}, {dst, FGAccess::Write}}, false, pass);
        } else {
            graph.AddPass(name, {{src, FGAccess::Read}, {dst, FGAccess::Write}}, false, pass);
        }
        return dst;
    };
    const u32 divisor = ResolveBloomDownsampleDivisor(caps);
    UVec2 size = (extent + UVec2{divisor - 1u}) / divisor;
    const auto current = schedule("hd2d_bloom_extract", size, source, receiver,
                                  Vec4{std::exp2(post_config.bloom.threshold_ev), 0.0f, Vec2{size}}, true);
    return BuildBloomPyramid(size, current, post_config.bloom, schedule);
}

struct CompositePlanParams {
    f32 cas_sharpness = 0.0f;
    f32 dof_max_blur_px = 0.0f;
    f32 dof_focus_y = kDefaultDofFocusCenterY;
    f32 dof_band_half = kDefaultDofBandHalfHeight;
    f32 dof_falloff = kDefaultDofFalloffWidth;
    f32 vig_intensity = 0.0f;
    f32 vig_roundness = 0.0f;
    f32 vig_smoothness = 0.0f;
};

[[nodiscard]] CompositePlanParams ExtractCompositePlanParams(const Hd2dPassPlan& post_plan,
                                                             const Hd2dPostConfig& cfg) noexcept {
    CompositePlanParams out{};
    out.vig_roundness = cfg.vignette.roundness;
    out.vig_smoothness = cfg.vignette.smoothness;
    for (const Hd2dPassDesc& p : post_plan.passes) {
        if (p.kind == Hd2dPassKind::CasSharpen) {
            out.cas_sharpness = p.param0;
        } else if (p.kind == Hd2dPassKind::TiltShiftDof) {
            out.dof_focus_y = p.param0;
            out.dof_band_half = p.param1;
            out.dof_falloff = p.param2;
            out.dof_max_blur_px = p.param3;
        } else if (p.kind == Hd2dPassKind::Vignette) {
            out.vig_intensity = p.param0;
            out.vig_roundness = p.param1;
            out.vig_smoothness = p.param2;
        }
    }
    return out;
}

bool Renderer::Impl::RenderCompositePass(CommandListHandle cmd, TextureHandle target, TextureHandle source_hdr,
                                         TextureHandle bloom, const Hd2dPassPlan& post_plan,
                                         TextureHandle aura_resolved) {
    const CompositePlanParams plan = ExtractCompositePlanParams(post_plan, post_config);
    const f32 total_exposure_ev =
        post_config.tonemap.exposure_ev + (continuity_active ? continuity_snapshot.exposure_ev : 0.0f);
    const f32 grade_strength = continuity_active ? std::clamp(continuity_snapshot.grade_strength, 0.0f, 1.0f) : 1.0f;
    Vec4 fade_flash{0.0f, 0.0f, 0.0f, 0.0f};
    constexpr f32 kMinVisibleImpact = 0.001f;
    constexpr f32 kImpactFlashScale = 0.20f;
    constexpr f32 kMaxImpactOpacity = 0.15f;
    ImpactPulse peak_pulse{};
    if (visual_fx.QueryPeakImpactPulse(peak_pulse) && peak_pulse.current_intensity > kMinVisibleImpact) {
        const Vec3 pulse_srgb = UnpackRgb24(peak_pulse.color_rgb);
        fade_flash =
            Vec4{pulse_srgb, std::clamp(peak_pulse.current_intensity * kImpactFlashScale, 0.0f, kMaxImpactOpacity)};
    }
    const Hd2dCompositeUniforms comp_u{
        Vec4{std::exp2(total_exposure_ev), post_config.tonemap.contrast, post_config.tonemap.saturation,
             ResolveTonemapOp(active_env.tonemap, post_config.tonemap.mode)},
        Vec4{bloom ? post_config.bloom.intensity : 0.0f, plan.vig_intensity, plan.vig_roundness, plan.vig_smoothness},
        fade_flash,
        Vec4{NeedsShaderSrgbEncode(swapchain_format) ? 1.0f : 0.0f, static_cast<f32>(post_config.color_grade),
             static_cast<f32>(post_config.hdr_mode), std::clamp(compare_split_x, 0.0f, 1.0f)},
        Vec4{post_config.hdr_peak_nits, post_config.hdr_paper_white_nits, plan.cas_sharpness,
             active_is_battle ? 0.0f : plan.dof_max_blur_px},
        Vec4{plan.dof_focus_y, plan.dof_band_half, plan.dof_falloff, grade_strength},
        Vec4{std::exp2(post_config.bloom.threshold_ev), post_config.fxaa ? 1.0f : 0.0f, 0.0f, 0.0f},
    };
    const TextureHandle receiver_tex = scene_receiver ? scene_receiver : black_tex;
    const bool bind_aura = aura_resolved && device.Valid(composite_aura_pso);
    FullscreenPassDesc desc{
        .debug_name = "hd2d_composite",
        .target = target,
        .cycle_target = false,
        .pipeline = composite_pso,
        .tex0 = source_hdr,
        .tex1 = bloom ? bloom : black_tex,
        .tex2 = receiver_tex,
        .sampler = linear,
        .tex2_sampler = nearest,
        .tex3_sampler = nearest,
        .uniform_bytes = std::as_bytes(std::span{&comp_u, 1u}),
    };
    if (bind_aura) {
        desc.debug_name = "hd2d_composite_aura";
        desc.pipeline = composite_aura_pso;
        desc.tex3 = aura_resolved;
    }
    return RunFullscreenPass(device, cmd, desc);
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
    key = HashPod(key, post_config.status_aura_fx);
    key = HashPod(key, aura_tracker.ActiveCount());
    for (usize i = 0u; i < aura_tracker.ActiveCount(); ++i) {
        const auto& s = aura_tracker.Slot(i);
        if (s.sample.instance != 0u) key = HashPod(key, s.sample);
        key = HashPod(key, s.foot_x_norm);
        key = HashPod(key, s.support_y_norm);
        key = HashPod(key, s.body_height_px);
        key = HashPod(key, s.clearance_px);
        key = HashPod(key, s.owner_key);
        key = HashPod(key, s.kind);
        key = HashPod(key, s.rgb24);
        key = HashPod(key, s.envelope);
        key = HashPod(key, s.intensity);
        key = HashPod(key, s.bounds_px);
    }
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
        key = HashPod(key, l.world_pos_rad);
        key = HashPod(key, l.screen_pos);
        key = HashPod(key, l.screen_radius);
        key = HashPod(key, l.linear_color);
        key = HashPod(key, l.intensity);
        key = HashPod(key, l.active);
    }
    key = HashPod(key, world_lighting.weather.wetness);
    key = HashPod(key, world_lighting.weather.fog_density);
    // Foot and light smoothing can advance while the source cells are unchanged.
    for (const auto& draw : shadow_draws) {
        key = HashPod(key, draw.projection);
        key = HashPod(key, draw.opacity);
    }
    for (const ShadowCasterDesc& c : visual_fx.ShadowCasters()) {
        key = HashPod(key, c.active);
        if (!c.active) continue;
        key = HashPod(key, c.foot_pos);
        key = HashPod(key, c.radius);
        key = HashPod(key, c.height);
        key = HashPod(key, c.opacity);
    }
    return HashWorldBatches(key, scene);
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
    const bool moving_fx = HasMovingFx(visual_fx, weather_particles, aura_tracker, post_config);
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
    return SubmitFrame(device, cmd, ok);
}

bool Renderer::Impl::Render(CommandListHandle cmd, TextureHandle target, UVec2 extent, const ViewportPlan& plan,
                            Vec4 clear) {
    const bool single_present_image = (scene.batches.size() == 1u && scene.batches.front().present_image);
    const UVec2 rt_extent = plan.uses_offscreen_target ? plan.render_extent : extent;
    const bool run_hdr = hd_post_active && !scene.Empty() && !single_present_image && EnsureHdrTargets(rt_extent);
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
        return SubmitFrame(device, cmd, ok, &scene);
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
    return SubmitFrame(device, cmd, ok);
}

} // namespace client
