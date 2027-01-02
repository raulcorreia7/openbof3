#include <engine/core/asset_store.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/vfs/text.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace client {

using namespace rhi;
using namespace internal;

namespace {

constexpr f32 kCrispPixelAnisotropy = 1.0f;

[[nodiscard]] constexpr SamplerDesc MakeLinear2DSamplerDesc(bool repeat = false) noexcept {
    return SamplerDesc{true, repeat, false, kCrispPixelAnisotropy};
}

[[nodiscard]] constexpr SamplerDesc MakePixelSamplerDesc(bool repeat = false) noexcept {
    return SamplerDesc{false, repeat, false, kCrispPixelAnisotropy};
}

struct PipelineSet {
    std::array<PipelineHandle, kScenePipelineCount> pipelines{};
    std::array<PipelineHandle, kScenePipelineCount> mask_pipelines{};
    std::array<PipelineHandle, kUiPipelineCount> ui_pipelines{};
    std::array<PipelineHandle, kUiPipelineCount> ui_mask_pipelines{};
    std::array<PipelineHandle, kScenePipelineCount> hd_pipelines{};
    std::array<PipelineHandle, kScenePipelineCount> hd_mask_pipelines{};
    std::array<PipelineHandle, kScenePipelineCount> world_pipelines{};
    std::array<PipelineHandle, kScenePipelineCount> world_hd_pipelines{};
    std::array<PipelineHandle, kScenePipelineCount> world_precise_pipelines{};
    std::array<PipelineHandle, kScenePipelineCount> world_hd_precise_pipelines{};
    PipelineHandle present_pipeline{};
    PipelineHandle present_target_pipeline{};
    PipelineHandle rc_compute_pso{};
    PipelineHandle ao_shadow_pso{};
    PipelineHandle shadow_cast_pso{};
    PipelineHandle shadow_atlas_pso{};
    PipelineHandle shadow_atlas_r32_pso{};
    PipelineHandle bloom_extract_pso{};
    PipelineHandle bloom_blur_pso{};
    PipelineHandle composite_pso{};
    PipelineHandle composite_aura_pso{};
    PipelineHandle aura_seed_bg_pso{};
    PipelineHandle aura_seed_actor_pso{};
    PipelineHandle aura_field_pso{};
    PipelineHandle aura_resolve_pso{};
    bool hd_ready = false;
    TextureFormat resolved_hdr_format = TextureFormat::RGBA8Unorm;
};

void DestroyHandle(Device& device, PipelineHandle& pso) noexcept {
    if (pso) {
        device.DestroyPipeline(pso);
        pso = {};
    }
}

void DestroyHdHandles(Device& device, PipelineSet& set) noexcept {
    for (PipelineHandle& pso : set.hd_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.hd_mask_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.world_hd_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.world_hd_precise_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle* pso : {&set.rc_compute_pso, &set.ao_shadow_pso, &set.shadow_cast_pso, &set.shadow_atlas_pso,
                                &set.shadow_atlas_r32_pso, &set.bloom_extract_pso, &set.bloom_blur_pso,
                                &set.composite_pso, &set.composite_aura_pso, &set.aura_seed_bg_pso,
                                &set.aura_seed_actor_pso, &set.aura_field_pso, &set.aura_resolve_pso}) {
        DestroyHandle(device, *pso);
    }
    set.hd_ready = false;
}

void DestroyPipelineSet(Device& device, PipelineSet& set) noexcept {
    for (PipelineHandle& pso : set.pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.mask_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.ui_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.ui_mask_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.world_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.world_precise_pipelines) DestroyHandle(device, pso);
    DestroyHandle(device, set.present_pipeline);
    DestroyHandle(device, set.present_target_pipeline);
    DestroyHdHandles(device, set);
}

[[nodiscard]] WorldShaderBlobs ExtractWorldShaders(const CompiledSceneShaders& s) {
    return WorldShaderBlobs{
        s.world_vertex,         s.world_frag_normal,       s.world_frag_cutout,
        s.world_frag_flash,     s.world_frag_flash_cutout, s.world_frag_hd_normal,
        s.world_frag_hd_cutout, s.world_frag_hd_flash,     s.world_frag_hd_flash_cutout,
    };
}

[[nodiscard]] MaskShaderBlobs ExtractMaskShaders(const CompiledSceneShaders& s) {
    return MaskShaderBlobs{s.vertex, s.frag_mask, s.frag_mask_cutout, s.frag_hd_mask, s.frag_hd_mask_cutout};
}

template <class CreateFn>
bool FillScenePipelineTable(Device& device, std::array<PipelineHandle, kScenePipelineCount>& table,
                            TextureFormat color_fmt, TextureFormat depth_fmt, bool hdr, CreateFn&& create_fn) {
    constexpr std::array kBlends{
        BlendState::Alpha,
        BlendState::Additive,
        BlendState::Subtractive,
        BlendState::PremultipliedAlpha,
    };
    constexpr usize kVariantsPerBlend = 8u;
    for (usize i = 0u; i < kScenePipelineCount; ++i) {
        const BlendState blend = kBlends[i / kVariantsPerBlend];
        const bool dt = ((i >> 2u) & 1u) != 0u;
        const bool dw = ((i >> 1u) & 1u) != 0u;
        const bool flash = (i & 1u) != 0u;
        const PipelineHandle pso = create_fn(PipelineCreateDesc{.color_format = color_fmt,
                                                                .depth_format = depth_fmt,
                                                                .blend_state = blend,
                                                                .depth_test = dt,
                                                                .depth_write = dw,
                                                                .solid_flash = flash,
                                                                .hdr = hdr});
        if (!device.Valid(pso)) return false;
        table[PipelineIndex(blend, dt, dw, flash)] = pso;
    }
    return true;
}

struct HdPipelineFormats {
    TextureFormat swap_fmt = TextureFormat::BGRA8Unorm;
    TextureFormat depth_fmt = TextureFormat::D32Float;
    TextureFormat hdr_fmt = TextureFormat::RGBA16Float;
};

void PrewarmHdPipelines(Device& device, const CompiledSceneShaders& shaders, const ExtraSceneShaderBlobs& extra,
                        const HdPipelineFormats& fmts, PipelineSet& out) {
    // Prewarm primary world HD and HD mask pipelines at init to eliminate first-frame hitches.
    const WorldShaderBlobs world_blobs = ExtractWorldShaders(shaders);
    const MaskShaderBlobs mask_blobs = ExtractMaskShaders(shaders);
    for (const bool dw : {false, true}) {
        const usize idx = PipelineIndex(BlendState::Alpha, true, dw, false);
        const PipelineCreateDesc wd{.color_format = fmts.hdr_fmt,
                                    .depth_format = fmts.depth_fmt,
                                    .blend_state = BlendState::Alpha,
                                    .depth_test = true,
                                    .depth_write = dw,
                                    .solid_flash = false,
                                    .hdr = true};
        out.world_hd_pipelines[idx] = CreateWorldPipeline(device, world_blobs, wd);
        if (!extra.world_precise.vertex.empty()) {
            out.world_hd_precise_pipelines[idx] = CreateWorldPipeline(device, extra.world_precise, wd);
        }
    }
    for (const bool dt : {false, true}) {
        const usize idx = PipelineIndex(BlendState::Alpha, dt, false, false);
        out.hd_mask_pipelines[idx] = CreateMaskPipeline(device, mask_blobs,
                                                        PipelineCreateDesc{.color_format = fmts.hdr_fmt,
                                                                           .depth_format = fmts.depth_fmt,
                                                                           .blend_state = BlendState::Alpha,
                                                                           .depth_test = dt,
                                                                           .depth_write = false,
                                                                           .alpha_mask = true,
                                                                           .hdr = true});
    }
}

void CreateOrganicAuraPipelines(Device& device, const CompiledSceneShaders& shaders, const ExtraSceneShaderBlobs& extra,
                                TextureFormat swap_fmt, PipelineSet& out) {
    if (extra.frag_hd2d_composite_aura.empty() || extra.frag_aura_seed_bg.empty() ||
        extra.frag_aura_seed_actor.empty() || extra.frag_aura_field.empty() || extra.frag_aura_resolve.empty()) {
        return;
    }
    constexpr u32 kCompositeAuraSamplerCount = 4u;
    out.composite_aura_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, extra.frag_hd2d_composite_aura, swap_fmt,
                                           kCompositeAuraSamplerCount, 1u, "hd2d_composite_aura"});
    out.aura_seed_bg_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, extra.frag_aura_seed_bg, TextureFormat::RGBA16Float,
                                           1u, 1u, "aura_seed_bg"});
    out.aura_seed_actor_pso = CreateAuraSeedActorPipeline(device, shaders.vertex, extra.frag_aura_seed_actor);
    out.aura_field_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, extra.frag_aura_field, TextureFormat::RGBA16Float,
                                           2u, 1u, "aura_field"});
    constexpr u32 kAuraResolveSamplers = 4u;
    out.aura_resolve_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, extra.frag_aura_resolve, TextureFormat::RGBA16Float,
                                           kAuraResolveSamplers, 1u, "aura_resolve"});
}

bool TryCreateHdPipelines(Device& device, const CompiledSceneShaders& shaders, const ExtraSceneShaderBlobs& extra,
                          const DeviceCapabilities& caps, const HdPipelineFormats& fmts, PipelineSet& out) {
    const bool ok =
        FillScenePipelineTable(device, out.hd_pipelines, fmts.hdr_fmt, fmts.depth_fmt, true,
                               [&](const PipelineCreateDesc& d) { return CreateHdPipeline(device, shaders, d); });
    if (!ok) {
        DestroyHdHandles(device, out);
        return false;
    }
    if (!extra.frag_light_ao_shadow.empty()) {
        out.shadow_cast_pso = CreateShadowCastPipeline(device, extra);
        if (caps.supports_sampled_depth) {
            out.shadow_atlas_pso = CreateShadowAtlasDepthPipeline(device, extra, TextureFormat::D32Float);
        }
        if (caps.supports_r32_float) {
            out.shadow_atlas_r32_pso = CreateShadowAtlasR32Pipeline(device, extra, fmts.depth_fmt);
        }
        constexpr u32 kAoShadowSamplerCount = 7u;
        constexpr u32 kAoShadowUniformCount = 2u;
        out.ao_shadow_pso = CreateFullscreenPostPipeline(
            device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, extra.frag_light_ao_shadow, fmts.hdr_fmt,
                                               kAoShadowSamplerCount, kAoShadowUniformCount, "light_ao_shadow"});
    }
    if (caps.supports_compute && !extra.comp_light_rc.empty()) {
        out.rc_compute_pso = CreateRcComputePipeline(device, extra.comp_light_rc);
    }
    // Repeated downsampling benefits from half precision on unconstrained devices.
    const auto bloom_format = SelectHdrTargetFormat(caps);
    out.bloom_extract_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, shaders.frag_bloom_extract, bloom_format, 2u, 1u,
                                           "hd2d_bloom_extract"});
    out.bloom_blur_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, shaders.frag_bloom_blur, bloom_format, 2u, 1u,
                                           "hd2d_bloom_blur"});
    constexpr u32 kCompositeSamplerCount = 3u;
    out.composite_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, shaders.frag_hd2d_composite, fmts.swap_fmt,
                                           kCompositeSamplerCount, 1u, "hd2d_composite"});
    CreateOrganicAuraPipelines(device, shaders, extra, fmts.swap_fmt, out);
    if (!device.Valid(out.bloom_extract_pso) || !device.Valid(out.bloom_blur_pso) || !device.Valid(out.composite_pso)) {
        DestroyHdHandles(device, out);
        return false;
    }

    PrewarmHdPipelines(device, shaders, extra, fmts, out);
    out.hd_ready = true;
    out.resolved_hdr_format = fmts.hdr_fmt;
    return true;
}

bool CreateUiPipelines(Device& device, const CompiledSceneShaders& shaders, TextureFormat swap_fmt, PipelineSet& out) {
    constexpr std::array kUiBlends{
        BlendState::Alpha,
        BlendState::Additive,
        BlendState::Subtractive,
        BlendState::PremultipliedAlpha,
    };
    for (const BlendState blend : kUiBlends) {
        for (const bool flash : {false, true}) {
            const usize idx = UiPipelineIndex(blend, flash);
            out.ui_pipelines[idx] = CreateUiPipeline(
                device, shaders,
                PipelineCreateDesc{.color_format = swap_fmt, .blend_state = blend, .solid_flash = flash});
            out.ui_mask_pipelines[idx] = CreateUiPipeline(
                device, shaders,
                PipelineCreateDesc{
                    .color_format = swap_fmt, .blend_state = blend, .solid_flash = flash, .alpha_mask = true});
            if (!device.Valid(out.ui_pipelines[idx]) || !device.Valid(out.ui_mask_pipelines[idx])) return false;
        }
    }
    return true;
}

// Prefer unsigned R11G11B10Float for HDR color targets whenever supported: it halves HDR bandwidth and
// guarantees hardware clamping at 0.0 on BlendState::Subtractive (REVERSE_SUBTRACT), preventing signed
// negative floats from erasing subsequent Additive passes (e.g. subtractive-mask + additive-fill fades).
[[nodiscard]] constexpr TextureFormat SelectSceneHdrFormat(const DeviceCapabilities& caps) noexcept {
    if (caps.supports_r11g11b10_float) return TextureFormat::R11G11B10Float;
    return SelectHdrTargetFormat(caps, false);
}

bool CreateScenePipelines(Device& device, const CompiledSceneShaders& shaders, const ExtraSceneShaderBlobs& extra,
                          TextureFormat format, TextureFormat depth_fmt, const DeviceCapabilities& caps,
                          PipelineSet& out) {
    if (!FillScenePipelineTable(device, out.pipelines, format, depth_fmt, false,
                                [&](const PipelineCreateDesc& d) { return CreatePipeline(device, shaders, d); })) {
        DestroyPipelineSet(device, out);
        return false;
    }
    out.present_pipeline =
        CreatePipeline(device, shaders,
                       PipelineCreateDesc{.color_format = format, .depth_format = depth_fmt, .present_nearest = true});
    out.present_target_pipeline = CreatePresentTargetPipeline(device, shaders, format);
    if (!device.Valid(out.present_pipeline) || !device.Valid(out.present_target_pipeline) ||
        !CreateUiPipelines(device, shaders, format, out)) {
        DestroyPipelineSet(device, out);
        return false;
    }
    if (HasHdrTargetSupport(caps) && !caps.is_software_rasterizer && ClassifyFeatureTier(caps) != FeatureTier::Basic) {
        const TextureFormat primary_hdr = SelectSceneHdrFormat(caps);
        const HdPipelineFormats primary_fmts{.swap_fmt = format, .depth_fmt = depth_fmt, .hdr_fmt = primary_hdr};
        if (!TryCreateHdPipelines(device, shaders, extra, caps, primary_fmts, out) &&
            primary_hdr != TextureFormat::RGBA16Float && caps.supports_hdr_float) {
            const HdPipelineFormats fallback_fmts{
                .swap_fmt = format, .depth_fmt = depth_fmt, .hdr_fmt = TextureFormat::RGBA16Float};
            (void)TryCreateHdPipelines(device, shaders, extra, caps, fallback_fmts, out);
        }
    }
    return true;
}

template <class StateT>
void AssignPipelineSet(StateT& state, PipelineSet& next, const CompiledSceneShaders& shaders,
                       const ExtraSceneShaderBlobs& extra) {
    state.pipelines = next.pipelines;
    state.mask_pipelines = {};
    state.ui_pipelines = next.ui_pipelines;
    state.ui_mask_pipelines = next.ui_mask_pipelines;
    state.hd_pipelines = next.hd_pipelines;
    state.hd_mask_pipelines = next.hd_mask_pipelines;
    state.world_pipelines = {};
    state.world_hd_pipelines = next.world_hd_pipelines;
    state.world_precise_pipelines = {};
    state.world_hd_precise_pipelines = next.world_hd_precise_pipelines;
    state.world_shaders = ExtractWorldShaders(shaders);
    state.world_precise_shaders = extra.world_precise;
    state.mask_shaders = ExtractMaskShaders(shaders);
    state.present_pipeline = next.present_pipeline;
    state.present_target_pipeline = next.present_target_pipeline;
    state.rc_compute_pso = next.rc_compute_pso;
    state.ao_shadow_pso = next.ao_shadow_pso;
    state.shadow_cast_pso = next.shadow_cast_pso;
    state.shadow_atlas_pso = next.shadow_atlas_pso;
    state.shadow_atlas_r32_pso = next.shadow_atlas_r32_pso;
    state.bloom_extract_pso = next.bloom_extract_pso;
    state.bloom_blur_pso = next.bloom_blur_pso;
    state.composite_pso = next.composite_pso;
    state.composite_aura_pso = next.composite_aura_pso;
    state.aura_seed_bg_pso = next.aura_seed_bg_pso;
    state.aura_seed_actor_pso = next.aura_seed_actor_pso;
    state.aura_field_pso = next.aura_field_pso;
    state.aura_resolve_pso = next.aura_resolve_pso;
    state.hd_pipelines_ready = next.hd_ready;
    if (next.hd_ready) state.hdr_format = next.resolved_hdr_format;
}

template <class StateT> [[nodiscard]] PipelineSet CollectPipelineSet(const StateT& state) noexcept {
    return PipelineSet{
        state.pipelines,
        state.mask_pipelines,
        state.ui_pipelines,
        state.ui_mask_pipelines,
        state.hd_pipelines,
        state.hd_mask_pipelines,
        state.world_pipelines,
        state.world_hd_pipelines,
        state.world_precise_pipelines,
        state.world_hd_precise_pipelines,
        state.present_pipeline,
        state.present_target_pipeline,
        state.rc_compute_pso,
        state.ao_shadow_pso,
        state.shadow_cast_pso,
        state.shadow_atlas_pso,
        state.shadow_atlas_r32_pso,
        state.bloom_extract_pso,
        state.bloom_blur_pso,
        state.composite_pso,
        state.composite_aura_pso,
        state.aura_seed_bg_pso,
        state.aura_seed_actor_pso,
        state.aura_field_pso,
        state.aura_resolve_pso,
        state.hd_pipelines_ready,
        state.hdr_format,
    };
}

[[nodiscard]] bool HasAnyHdPostFeature(const Hd2dPostConfig& effective_post,
                                       const sim::RenderFrameOutput* frame = nullptr) noexcept {
    return effective_post.modern_lighting || effective_post.HasShadowEffects() ||
           effective_post.radiance_cascades != LightingQuality::Off || effective_post.bloom.enabled ||
           effective_post.vignette.enabled || effective_post.diorama_details || effective_post.color_grade != 0u ||
           effective_post.hdr_mode != 0u || effective_post.depth_fog != EffectIntensity::Off ||
           effective_post.occlusion_reveal != 0u || effective_post.pbr_shading != EffectIntensity::Off ||
           effective_post.status_aura_fx != EffectIntensity::Off ||
           (effective_post.water_effects != EffectIntensity::Off &&
            (!frame || std::ranges::any_of(frame->draw_meta,
                                           [](const auto& m) { return m.render_class == kDrawMetaRenderClassWater; })));
}

[[nodiscard]] bool ShouldRunHdPost(const sim::RenderFrameOutput& frame, const Hd2dPostConfig& effective_post,
                                   const rhi::DeviceCapabilities& caps, bool hd_ready) noexcept {
    if (!hd_ready || caps.is_software_rasterizer || rhi::ClassifyFeatureTier(caps) == rhi::FeatureTier::Basic ||
        !rhi::HasHdrTargetSupport(caps)) {
        return false;
    }
    const bool has_world = frame.camera.active || !frame.world_meshes.empty() || !frame.world_sprites.empty() ||
                           !frame.retained_mesh_draws.empty();
    return has_world && (frame.environment.hd_lighting || frame.environment.tonemap != 0u ||
                         HasAnyHdPostFeature(effective_post, &frame));
}

[[nodiscard]] TextureHandle CreateParticleAtlasTexture(Device& device) {
    std::vector<byte> atlas_rgba;
    u32 atlas_w = 0u;
    u32 atlas_h = 0u;
    BuildProceduralParticleAtlasRgba8(atlas_rgba, atlas_w, atlas_h);
    const TextureHandle ptex =
        device.CreateTexture({atlas_w, atlas_h, 1u, TextureFormat::RGBA8Unorm, "particle_atlas", false, true});
    if (device.Valid(ptex) && device.UploadTextureRgba8(ptex, ByteSpan{atlas_rgba})) {
        return ptex;
    }
    if (device.Valid(ptex)) {
        device.DestroyTexture(ptex);
    }
    return {};
}

template <class StateT>
[[nodiscard]] bool UploadExtensionTexture(StateT& state, const io::Vfs& vfs, const Str& pack_name, StrView file,
                                          u64 id) {
    constexpr usize kMaxExtFileBytes = 64u * 1024u * 1024u;
    const Str path = Str{modding::sprite_ext_internal::kSpriteExtRootDir} + "/" + pack_name + "/" + Str{file};
    auto raw = io::ReadText(vfs, path, kMaxExtFileBytes);
    if (!raw) raw = io::ReadText(vfs, file, kMaxExtFileBytes);
    if (!raw || raw->empty()) {
        ENGINE_LOG_WARN("renderer", Str{"sprite extension texture not found in VFS: "} + path);
        return false;
    }
    auto decoded = core::DecodeTextureBytes(std::as_bytes(std::span{*raw}), file, pack_name);
    if (!decoded) {
        ENGINE_LOG_WARN("renderer", Str{"sprite extension texture decode failed: "} + path);
        return false;
    }
    auto& slot = state.world_textures[id];
    auto& device = state.device;
    if (!slot.rows.empty()) slot.Release(device);
    device.BeginUploadBatch();
    const bool uploaded = slot.texture.UploadAsset(device, TextureAssetKey{id, state.sprite_ext_tex_revision},
                                                   {decoded->width, decoded->height}, decoded->rgba8,
                                                   TextureFormat::RGBA8Unorm, decoded->additional_mips);
    if (!device.EndUploadBatch() || !uploaded) {
        slot.Release(device);
        state.world_textures.erase(id);
        ENGINE_LOG_WARN("renderer", Str{"sprite extension GPU upload failed: "} + path);
        return false;
    }
    slot.revision = state.sprite_ext_tex_revision;
    slot.source_rg = decoded->source_rg;
    slot.nearest = true;
    slot.seen = false;
    return true;
}

template <class StateT> bool InitScenePipelinesAndSamplers(StateT& state) {
    auto& device = state.device;
    const auto shaders =
        CompileSceneShaders(state.filter, state.shader_cache, state.shader_dir, &state.last_shader_error, state.jobs);
    if (!shaders) return false;
    const auto extra =
        CompileExtraSceneShaders(*shaders, state.shader_cache, state.shader_dir, &state.last_shader_error, state.jobs);
    if (!extra) return false;
    state.swapchain_format = device.SwapchainFormat(rhi::WindowHandle{state.window});
    state.hdr_format = SelectSceneHdrFormat(state.caps);
    PipelineSet set{};
    if (!CreateScenePipelines(device, *shaders, *extra, state.swapchain_format, state.depth_format, state.caps, set)) {
        return false;
    }
    AssignPipelineSet(state, set, *shaders, *extra);
    state.linear = device.CreateSampler(MakeLinear2DSamplerDesc(false));
    state.nearest = device.CreateSampler(MakePixelSamplerDesc(false));
    state.linear_repeat = device.CreateSampler(MakeLinear2DSamplerDesc(true));
    state.nearest_repeat = device.CreateSampler(MakePixelSamplerDesc(true));
    state.shadow_compare_sampler = device.CreateSampler(SamplerDesc{true, false, false, kCrispPixelAnisotropy, true});
    state.anisotropy_enabled = false;
    if (!device.Valid(state.linear) || !device.Valid(state.nearest) || !device.Valid(state.linear_repeat) ||
        !device.Valid(state.nearest_repeat) || !device.Valid(state.shadow_compare_sampler)) {
        return false;
    }
    state.particle_atlas_tex = CreateParticleAtlasTexture(device);
    state.scene.particle_atlas_tex = state.particle_atlas_tex;
    return true;
}

} // namespace

Renderer::Impl::~Impl() {
    post_frame_graph.ReleaseTransientTextures(device);
    PipelineSet set = CollectPipelineSet(*this);
    DestroyPipelineSet(device, set);
    DestroyRetainedMeshBuffers();
    for (auto* cache : {&world_textures, &sprite_ext_stash}) {
        for (auto& [id, slot] : *cache) {
            (void)id;
            slot.Release(device);
        }
        cache->clear();
    }
    sprite_ext_texture_ids.clear();
    if (present_vb) {
        device.DestroyBuffer(present_vb);
        present_vb = {};
    }
    if (shadow_caster_vb) {
        device.DestroyBuffer(shadow_caster_vb);
        shadow_caster_vb = {};
        shadow_caster_vb_capacity = 0u;
    }
    for (SamplerHandle* sh : {&linear, &nearest, &linear_repeat, &nearest_repeat, &shadow_compare_sampler}) {
        if (*sh) device.DestroySampler(*sh);
        *sh = {};
    }
    RetireHdrTargets();
    RetireOffscreenTargets();
    if (black_tex) device.DestroyTexture(black_tex);
    if (particle_atlas_tex) device.DestroyTexture(particle_atlas_tex);
    if (window != nullptr) device.ReleaseWindow(rhi::WindowHandle{window});
}

bool Renderer::Impl::RebuildPipelines(TextureFormat next_format, StrView next_shader_dir, cstr fail_msg) {
    Str error;
    const auto shaders = CompileSceneShaders(filter, shader_cache, next_shader_dir, &error, jobs);
    if (!shaders) {
        last_shader_error = error.empty() ? Str{"shader compilation failed"} : std::move(error);
        return false;
    }
    const auto extra = CompileExtraSceneShaders(*shaders, shader_cache, next_shader_dir, &error, jobs);
    if (!extra) {
        last_shader_error = error.empty() ? Str{"extra shader compilation failed"} : std::move(error);
        return false;
    }
    PipelineSet next{};
    if (!CreateScenePipelines(device, *shaders, *extra, next_format, depth_format, caps, next)) {
        last_shader_error = fail_msg;
        return false;
    }
    PipelineSet old = CollectPipelineSet(*this);
    if ((old.hd_ready && !next.hd_ready) || (old.composite_aura_pso && !next.composite_aura_pso)) {
        DestroyPipelineSet(device, next);
        last_shader_error = fail_msg;
        return false;
    }
    AssignPipelineSet(*this, next, *shaders, *extra);
    // SDL releases the retired pipelines once the GPU has finished using them.
    DestroyPipelineSet(device, old);
    InvalidateSceneColorCache();
    hdr_failed_extent = {};
    return true;
}

bool Renderer::Impl::RebuildSwapchainFormatResources(TextureFormat next_format) {
    if (!RebuildPipelines(next_format, shader_dir, "swapchain format pipeline rebuild failed")) return false;
    swapchain_format = next_format;
    if (scene_color) {
        device.DestroyTexture(scene_color);
        scene_color = {};
        scene_color_size = {};
    }
    RetireHdrTargets();
    return true;
}

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

usize Renderer::QuadCapacity() noexcept {
    return kMaxIndexedQuadCapacity;
}

void Renderer::SetPostConfig(const Hd2dPostConfig& config) noexcept {
    if (!m_impl) return;
    m_impl->raw_post_config = config;
    m_impl->post_config = ResolveEffectivePostConfig(config, m_impl->caps);
    m_impl->InvalidateSceneColorCache();
    m_impl->hdr_failed_extent = {};
    if (m_impl->post_config.status_aura_fx == EffectIntensity::Off) {
        m_impl->aura_tracker.Reset();
    }
    if (!HasAnyHdPostFeature(m_impl->post_config)) {
        m_impl->RetireHdrTargets();
    }
}

void Renderer::SetDisplayConfig(const DisplayConfig& config) noexcept {
    if (!m_impl || m_impl->display_config == config) return;
    m_impl->display_config = config;
    m_impl->viewport_cache.Invalidate();
    m_impl->InvalidateSceneColorCache();
    m_impl->hdr_failed_extent = {};
}

void Renderer::SetCompareSplit(f32 split_x) noexcept {
    if (!m_impl) return;
    const f32 sanitized = std::isfinite(split_x) ? std::clamp(split_x, 0.0f, 1.0f) : 0.0f;
    if (m_impl->compare_split_x == sanitized) return;
    m_impl->compare_split_x = sanitized;
    m_impl->InvalidateSceneColorCache();
}

f32 Renderer::CompareSplit() const noexcept {
    return m_impl ? m_impl->compare_split_x : 0.0f;
}

ViewportPlan Renderer::ResolveViewport(u32 width, u32 height, bool camera_allow_widescreen) const noexcept {
    DisplayInput in{};
    in.drawable_width = in.logical_width = static_cast<i32>(width);
    in.drawable_height = in.logical_height = static_cast<i32>(height);
    if (!m_impl) return ResolveViewportPlan(in, DisplayConfig{}, camera_allow_widescreen);
    return m_impl->viewport_cache.Resolve(in, m_impl->display_config, camera_allow_widescreen,
                                          m_impl->caps.max_texture_dim);
}

bool Renderer::Open(void* window, const UiFonts* fonts, PresentationFilter filter, cstr shader_override_dir,
                    core::JobSystem* jobs, cstr shader_cache_dir) {
    if (m_impl || Device::Backend() == RHIBackendKind::Null) return false;
    auto state = std::make_unique<Impl>();
    auto& device = state->device;
    if (!device.IsReady() || !state->atlas.shaper.SetFonts(fonts ? *fonts : ResolveUiAssets({}).fonts, kFontSize))
        return false;
    if (window != nullptr && !device.ClaimWindow(rhi::WindowHandle{window})) return false;
    state->window = window;
    state->filter = filter;
    state->shader_dir = shader_override_dir != nullptr ? Str{shader_override_dir} : Str{};
    if (shader_cache_dir != nullptr && *shader_cache_dir != '\0') {
        state->shader_cache = rhi::ShaderCache{Str{shader_cache_dir}};
    }
    state->jobs = jobs;
    state->caps = device.CachedCapabilities();
    state->depth_format = state->caps.preferred_depth_format;
    state->post_config = ResolveEffectivePostConfig(state->raw_post_config, state->caps);
    if (!InitScenePipelinesAndSamplers(*state)) return false;
    state->last_shader_error.clear();
    ENGINE_LOG_INFO("renderer", Str{"RHI driver="} + Str{device.DriverName()} + (window ? " swapchain" : " offscreen"));
    m_impl = std::move(state);
    return true;
}

bool Renderer::ReloadShaders(cstr shader_override_dir) {
    if (!m_impl) return false;
    auto& state = *m_impl;
    const Str next_dir = shader_override_dir != nullptr ? Str{shader_override_dir} : state.shader_dir;
    state.shader_cache.ClearMemoryCache();
    if (!state.RebuildPipelines(state.swapchain_format, next_dir, "pipeline creation failed")) return false;
    state.shader_dir = next_dir;
    ++state.shader_reload_count;
    state.last_shader_error.clear();
    return true;
}

u64 Renderer::ShaderReloadCount() const noexcept {
    return m_impl ? m_impl->shader_reload_count : 0u;
}

core::StrView Renderer::LastShaderError() const noexcept {
    return m_impl ? core::StrView{m_impl->last_shader_error} : core::StrView{};
}

const rhi::DeviceCapabilities& Renderer::Caps() const noexcept {
    static constexpr rhi::DeviceCapabilities kEmptyCaps{};
    return m_impl ? m_impl->caps : kEmptyCaps;
}

core::StrView Renderer::DriverName() const noexcept {
    return m_impl ? m_impl->device.DriverName() : core::StrView{"unavailable"};
}

bool Renderer::AnisotropyEnabled() const noexcept {
    return m_impl && m_impl->anisotropy_enabled;
}

VisualFxSystem& Renderer::VisualFx() noexcept {
    static VisualFxSystem fallback_fx{};
    return m_impl ? m_impl->visual_fx : fallback_fx;
}

const VisualFxSystem& Renderer::VisualFx() const noexcept {
    static const VisualFxSystem empty_fx{};
    return m_impl ? m_impl->visual_fx : empty_fx;
}

WeatherParticlePool& Renderer::WeatherParticles() noexcept {
    static WeatherParticlePool fallback_pool{};
    return m_impl ? m_impl->weather_particles : fallback_pool;
}

const WeatherParticlePool& Renderer::WeatherParticles() const noexcept {
    static const WeatherParticlePool empty_pool{};
    return m_impl ? m_impl->weather_particles : empty_pool;
}

VisualDispatchResult Renderer::DispatchAliveWorldCue(AliveWorldCue cue, Vec2 screen_pos, f32 view_z) noexcept {
    if (!m_impl) return {};
    auto anchor = m_impl->visual_fx.MapScreen(screen_pos.x, screen_pos.y);
    anchor.view_z = view_z;
    const auto desc = MakeAliveWorldCueAt(cue, anchor);
    const VisualDispatchResult res = m_impl->visual_fx.Dispatch(desc, m_impl->weather_particles);
    if (res.emitted_particles > 0u || res.impulse_id != 0u || res.wave_triggered) {
        ++m_impl->fx_epoch;
        m_impl->InvalidateSceneColorCache();
    }
    return res;
}

bool Renderer::SubmitLocalLight(const LocalLightSlot& light) noexcept {
    if (!m_impl) return false;
    const bool ok = m_impl->visual_fx.SubmitLocalLight(light);
    if (ok) {
        ++m_impl->fx_epoch;
        m_impl->InvalidateSceneColorCache();
    }
    return ok;
}

bool Renderer::SubmitShadowCaster(const ShadowCasterDesc& caster) noexcept {
    if (!m_impl) return false;
    const bool ok = m_impl->visual_fx.SubmitShadowCaster(caster);
    if (ok) {
        ++m_impl->fx_epoch;
        m_impl->InvalidateSceneColorCache();
    }
    return ok;
}

void Renderer::SeekVisualFx(f32 elapsed_sec) noexcept {
    if (!m_impl || !std::isfinite(elapsed_sec) || elapsed_sec < 0.0f) return;
    auto& state = *m_impl;
    state.anim_time_sec = elapsed_sec;
    state.scene.last_anim_time_sec = elapsed_sec;
    state.aura_tracker.Reset();
    state.visual_fx.Reset();
    state.weather_particles.Clear();
    state.active_weather = {};
    state.last_weather_motion.reset();
    state.has_world_cam = false;
    state.particle_pan_applied = false;
    state.continuity_active = false;
    state.last_cue_sample = 0u;
    ++state.fx_epoch;
    state.InvalidateSceneColorCache();
}

void Renderer::StepVisualFx(f32 dt_sec, Vec2 cam_delta_norm) noexcept {
    if (!m_impl || dt_sec <= 0.0f) return;
    m_impl->anim_time_sec += dt_sec;
    const bool was_blending = m_impl->continuity_active && m_impl->continuity.IsBlending();
    if (m_impl->continuity_active) {
        m_impl->continuity_snapshot = m_impl->continuity.Step(dt_sec);
    }
    const bool aura_muted = m_impl->post_config.reduced_motion || m_impl->post_config.flash_reduction;
    m_impl->aura_tracker.StepClock(dt_sec, aura_muted);
    const bool had_fx = m_impl->visual_fx.ActiveLocalLightCount() > 0u ||
                        m_impl->visual_fx.ActiveImpactPulseCount() > 0u ||
                        m_impl->weather_particles.ActiveCount() > 0u || m_impl->aura_tracker.HasActive() ||
                        (m_impl->active_weather.enabled && m_impl->active_weather.intensity > 0.0f) ||
                        m_impl->active_weather.gust_strength > 0.0f || was_blending;
    m_impl->visual_fx.Step(dt_sec);
    m_impl->weather_particles.Step(dt_sec, m_impl->active_weather, cam_delta_norm.x, cam_delta_norm.y);
    if (cam_delta_norm.x != 0.0f || cam_delta_norm.y != 0.0f) m_impl->particle_pan_applied = true;
    if (had_fx || m_impl->weather_particles.ActiveCount() > 0u) {
        ++m_impl->fx_epoch;
        m_impl->InvalidateSceneColorCache();
    }
}

SceneContinuityController& Renderer::Continuity() noexcept {
    static SceneContinuityController fallback_cont{};
    return m_impl ? m_impl->continuity : fallback_cont;
}

const SceneContinuityController& Renderer::Continuity() const noexcept {
    static const SceneContinuityController empty_cont{};
    return m_impl ? m_impl->continuity : empty_cont;
}

void Renderer::BeginPresentationPhase(PresentationPhase phase, const ContinuitySnapshot& target,
                                      f32 blend_sec) noexcept {
    if (!m_impl) return;
    m_impl->continuity.BeginPhase(phase, target, blend_sec);
    m_impl->continuity_snapshot = m_impl->continuity.Current();
    m_impl->continuity_active = true;
    ++m_impl->fx_epoch;
    m_impl->InvalidateSceneColorCache();
}

void Renderer::BeginSubstatePreserve(PresentationPhase phase) noexcept {
    if (!m_impl) return;
    m_impl->continuity.BeginSubstatePreserve(phase);
    m_impl->continuity_snapshot = m_impl->continuity.Current();
    m_impl->continuity_active = true;
    ++m_impl->fx_epoch;
    m_impl->InvalidateSceneColorCache();
}

void Renderer::NotifySceneWarp(PresentationPhase phase, const ContinuitySnapshot& target) noexcept {
    if (!m_impl) return;
    m_impl->continuity.NotifySceneWarp(phase, target);
    m_impl->continuity_snapshot = m_impl->continuity.Current();
    m_impl->continuity_active = true;
    ++m_impl->fx_epoch;
    m_impl->InvalidateSceneColorCache();
}

core::Expected<usize, core::Str> Renderer::ReloadSpriteExtensions(const io::Vfs& vfs) {
    if (!m_impl) return std::unexpected(core::Str{"renderer not initialized"});
    modding::SpriteExtensionRegistry fresh{};
    auto packs = modding::LoadSpriteExtensionPacks(vfs);
    if (!packs) return std::unexpected(std::move(packs.error()));

    ++m_impl->sprite_ext_tex_revision;
    ankerl::unordered_dense::set<u64> seen_ids;
    for (auto& pack : *packs) {
        for (const auto& tile : pack.tiles) {
            const auto upload = [&](StrView file) {
                const u64 id = tile.TextureId(file);
                if (id == 0u || seen_ids.contains(id)) return;
                if (UploadExtensionTexture(*m_impl, vfs, pack.pack_name, file, id)) seen_ids.insert(id);
            };
            upload(tile.file_1x);
            upload(tile.file_4x);
            for (const Str& f : tile.anim.frames_1x) upload(f);
            for (const Str& f : tile.anim.frames_4x) upload(f);
            upload(tile.material.normal_map);
            upload(tile.material.orm_map);
            upload(tile.material.emissive_map);
        }
        fresh.RegisterPack(std::move(pack));
    }

    // Retire previously uploaded extension textures that are no longer referenced.
    for (const u64 old_id : m_impl->sprite_ext_texture_ids) {
        if (seen_ids.contains(old_id)) continue;
        for (auto* cache : {&m_impl->world_textures, &m_impl->sprite_ext_stash}) {
            const auto it = cache->find(old_id);
            if (it == cache->end()) continue;
            it->second.Release(m_impl->device);
            cache->erase(it);
        }
    }
    m_impl->sprite_ext_texture_ids.assign(seen_ids.begin(), seen_ids.end());
    m_impl->sprite_extensions = std::move(fresh);
    ++m_impl->fx_epoch;
    m_impl->InvalidateSceneColorCache();
    return packs->size();
}

modding::SpriteExtensionRegistry& Renderer::SpriteExtensions() noexcept {
    static modding::SpriteExtensionRegistry fallback_reg{};
    return m_impl ? m_impl->sprite_extensions : fallback_reg;
}

const modding::SpriteExtensionRegistry& Renderer::SpriteExtensions() const noexcept {
    static const modding::SpriteExtensionRegistry empty_reg{};
    return m_impl ? m_impl->sprite_extensions : empty_reg;
}

void Renderer::SetSpriteExtensionHook(modding::SpriteExtensionScriptHook hook) noexcept {
    if (!m_impl) return;
    m_impl->sprite_extension_hook = std::move(hook);
    ++m_impl->fx_epoch;
    m_impl->InvalidateSceneColorCache();
}

void Renderer::SetActiveAreaId(u32 area_id) noexcept {
    if (!m_impl || m_impl->active_area_id == area_id) return;
    m_impl->active_area_id = area_id;
    m_impl->InvalidateSceneColorCache();
}

const WorldLightingState& Renderer::ActiveWorldLighting() const noexcept {
    static const WorldLightingState empty_lighting{};
    return m_impl ? m_impl->world_lighting : empty_lighting;
}

usize Renderer::LastPostPassCount() const noexcept {
    return m_impl ? m_impl->last_post_pass_count : 0u;
}

u64 Renderer::SceneColorCacheHits() const noexcept {
    return m_impl ? m_impl->scene_color_cache_hits : 0u;
}

u64 Renderer::SceneColorCacheMisses() const noexcept {
    return m_impl ? m_impl->scene_color_cache_misses : 0u;
}

bool Renderer::ReadOffscreenRgba8(MutByteSpan pixels) {
    return m_impl && !m_impl->window && m_impl->device.DownloadTextureRgba8(m_impl->offscreen.handle, pixels);
}

bool Renderer::Draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path,
                    const sim::HostBridge* retained_bridge) {
    ENGINE_PROFILE_ZONE_NAMED("renderer_draw");
    if (!m_impl || (m_impl->window != nullptr && png_path != nullptr)) return false;
    auto& state = *m_impl;
    auto& device = state.device;
    state.active_env = frame.environment;
    const WeatherAtmosphere atmo = ResolveWeatherAtmosphere(frame.environment, state.post_config);
    const bool vanilla_disabled =
        !state.post_config.modern_lighting && state.post_config.radiance_cascades == LightingQuality::Off &&
        state.post_config.soft_shadows == LightingQuality::Off && !frame.environment.hd_lighting;
    const bool weather_active = atmo.intensity > 0.0f && atmo.preset != WeatherPreset::Clear;
    state.active_weather = weather_active ? MakeDefaultWeatherConfig(atmo.preset, atmo.intensity) : WeatherConfig{};
    state.active_weather.indoor_or_menu = frame.environment.interior || frame.menu_editing;
    state.active_weather.reduced_motion = state.post_config.reduced_motion;
    state.active_weather.gust_strength =
        (!vanilla_disabled && atmo.intensity > 0.0f) ? std::clamp(atmo.intensity, 0.0f, 1.0f) : 0.0f;
    if (state.continuity_active && state.continuity_snapshot.weather_intensity > 0.0f) {
        state.active_weather.intensity =
            std::max(state.active_weather.intensity, state.continuity_snapshot.weather_intensity);
        state.active_weather.gust_strength = std::max(
            state.active_weather.gust_strength, std::clamp(state.continuity_snapshot.weather_intensity, 0.0f, 1.0f));
    }
    state.active_is_battle = (state.continuity_active && state.continuity.ActivePhase() == PresentationPhase::Battle) ||
                             core::EqualsIgnoreCaseAscii(frame.active_mode, "battle");
    if (state.continuity_active && frame.menu_editing && state.continuity.ActivePhase() != PresentationPhase::Menu) {
        state.continuity.BeginSubstatePreserve(PresentationPhase::Menu);
        state.continuity_snapshot = state.continuity.Current();
    }
    state.weather_particles.SetVanillaDisabled(vanilla_disabled);
    const auto update_hd_post = [&]() noexcept {
        state.hd_post_active = ShouldRunHdPost(frame, state.post_config, state.caps, state.hd_pipelines_ready) &&
                               device.Valid(state.composite_pso);
    };
    update_hd_post();

    if (state.window == nullptr && (width == 0u || height == 0u)) return false;
    const auto cmd = device.BeginCommandList();
    TextureHandle target{};
    UVec2 extent{width, height};
    if (state.window != nullptr) {
        if (!device.AcquireSwapchainTexture(cmd, rhi::WindowHandle{state.window}, target, extent.x, extent.y)) {
            (void)device.Submit(cmd);
            return false;
        }
        if (!target || extent.x == 0u || extent.y == 0u) {
            (void)device.Submit(cmd);
            return true;
        }
        const TextureFormat current_fmt = device.SwapchainFormat(rhi::WindowHandle{state.window});
        if (current_fmt != state.swapchain_format) {
            if (!state.RebuildSwapchainFormatResources(current_fmt)) {
                (void)device.Submit(cmd);
                return false;
            }
            update_hd_post();
        }
    }

    const bool allow_wide = !frame.camera.active || frame.camera.allow_widescreen;
    ViewportPlan plan = ResolveViewport(extent.x, extent.y, allow_wide);
    const UVec2 clamped = ClampRenderExtentToLimit(plan.render_extent, state.caps.max_texture_dim);
    if (clamped != plan.render_extent) {
        plan.render_extent = clamped;
        plan.uses_offscreen_target = true;
    }
    if (!state.Prepare(cmd, frame, plan.render_extent, retained_bridge)) {
        (void)device.Submit(cmd);
        return false;
    }
    if (state.window == nullptr) {
        if (!state.offscreen.Resize(device, extent, true)) {
            (void)device.Submit(cmd);
            return false;
        }
        target = state.offscreen.handle;
    }
    if (!state.Render(cmd, target, extent, plan, frame.clear_color)) return false;
    return state.window != nullptr || png_path == nullptr || Capture(device, state.offscreen, png_path);
}

void Renderer::DrainRetiredMeshes(sim::HostBridge& bridge) noexcept {
    if (m_impl) {
        m_impl->DrainRetiredMeshes(bridge);
    } else {
        bridge.retired_mesh_ids.clear();
    }
}

} // namespace client
