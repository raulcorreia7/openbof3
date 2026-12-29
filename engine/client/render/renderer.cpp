#include <engine/core/log/log.hpp>
#include <engine/core/profile.hpp>

#include "renderer_impl.hpp"

#include <array>
#include <memory>
#include <utility>

namespace client {

using namespace rhi;
using namespace internal;

namespace {

constexpr usize kScenePipelineCount = 24u;
constexpr f32 kCrispPixelAnisotropy = 1.0f;

[[nodiscard]] constexpr SamplerDesc MakeLinear2DSamplerDesc() noexcept {
    return SamplerDesc{true, false, false, kCrispPixelAnisotropy};
}

[[nodiscard]] constexpr SamplerDesc MakePixelSamplerDesc() noexcept {
    return SamplerDesc{false, false, false, kCrispPixelAnisotropy};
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
    PipelineHandle present_pipeline{};
    PipelineHandle present_target_pipeline{};
    PipelineHandle bloom_extract_pso{};
    PipelineHandle bloom_blur_pso{};
    PipelineHandle composite_pso{};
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
    DestroyHandle(device, set.bloom_extract_pso);
    DestroyHandle(device, set.bloom_blur_pso);
    DestroyHandle(device, set.composite_pso);
    set.hd_ready = false;
}

void DestroyPipelineSet(Device& device, PipelineSet& set) noexcept {
    for (PipelineHandle& pso : set.pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.mask_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.ui_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.ui_mask_pipelines) DestroyHandle(device, pso);
    for (PipelineHandle& pso : set.world_pipelines) DestroyHandle(device, pso);
    DestroyHandle(device, set.present_pipeline);
    DestroyHandle(device, set.present_target_pipeline);
    DestroyHdHandles(device, set);
}

[[nodiscard]] WorldShaderBlobs ExtractWorldShaders(const CompiledSceneShaders& shaders) {
    return WorldShaderBlobs{
        shaders.world_vertex,         shaders.world_frag_normal,       shaders.world_frag_cutout,
        shaders.world_frag_flash,     shaders.world_frag_flash_cutout, shaders.world_frag_hd_normal,
        shaders.world_frag_hd_cutout, shaders.world_frag_hd_flash,     shaders.world_frag_hd_flash_cutout,
    };
}

[[nodiscard]] MaskShaderBlobs ExtractMaskShaders(const CompiledSceneShaders& shaders) {
    return MaskShaderBlobs{
        shaders.vertex, shaders.frag_mask, shaders.frag_mask_cutout, shaders.frag_hd_mask, shaders.frag_hd_mask_cutout,
    };
}

bool TryCreateHdPipelines(Device& device, const CompiledSceneShaders& shaders, TextureFormat swap_fmt,
                          TextureFormat depth_fmt, TextureFormat hdr_fmt, PipelineSet& out) {
    constexpr std::array kBlends{BlendState::Alpha, BlendState::Additive, BlendState::Subtractive};
    for (const BlendState blend : kBlends) {
        for (const bool dt : {false, true}) {
            for (const bool dw : {false, true}) {
                for (const bool flash : {false, true}) {
                    const PipelineHandle pso = CreateHdPipeline(device, shaders,
                                                                PipelineCreateDesc{.color_format = hdr_fmt,
                                                                                   .depth_format = depth_fmt,
                                                                                   .blend_state = blend,
                                                                                   .depth_test = dt,
                                                                                   .depth_write = dw,
                                                                                   .solid_flash = flash,
                                                                                   .hdr = true});
                    if (!device.Valid(pso)) {
                        DestroyHdHandles(device, out);
                        return false;
                    }
                    out.hd_pipelines[PipelineIndex(blend, dt, dw, flash)] = pso;
                }
            }
        }
    }
    out.bloom_extract_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, shaders.frag_bloom_extract, hdr_fmt, 1u, 1u,
                                           "hd2d_bloom_extract"});
    out.bloom_blur_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, shaders.frag_bloom_blur, hdr_fmt, 1u, 1u,
                                           "hd2d_bloom_blur"});
    out.composite_pso = CreateFullscreenPostPipeline(
        device, FullscreenPostPipelineDesc{shaders.fullscreen_vert, shaders.frag_hd2d_composite, swap_fmt, 2u, 1u,
                                           "hd2d_composite"});
    if (!device.Valid(out.bloom_extract_pso) || !device.Valid(out.bloom_blur_pso) || !device.Valid(out.composite_pso)) {
        DestroyHdHandles(device, out);
        return false;
    }
    out.hd_ready = true;
    out.resolved_hdr_format = hdr_fmt;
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

bool CreateScenePipelines(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
                          TextureFormat depth_fmt, const DeviceCapabilities& caps, PipelineSet& out) {
    constexpr std::array kBlends{BlendState::Alpha, BlendState::Additive, BlendState::Subtractive};
    for (const BlendState blend : kBlends) {
        for (const bool dt : {false, true}) {
            for (const bool dw : {false, true}) {
                for (const bool flash : {false, true}) {
                    const PipelineHandle pso = CreatePipeline(device, shaders,
                                                              PipelineCreateDesc{.color_format = format,
                                                                                 .depth_format = depth_fmt,
                                                                                 .blend_state = blend,
                                                                                 .depth_test = dt,
                                                                                 .depth_write = dw,
                                                                                 .solid_flash = flash});
                    if (!device.Valid(pso)) {
                        DestroyPipelineSet(device, out);
                        return false;
                    }
                    out.pipelines[PipelineIndex(blend, dt, dw, flash)] = pso;
                }
            }
        }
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
    // Probe HDR pipeline creation with clean fallback: preferred HDR -> RGBA16Float -> LDR-only.
    if (HasHdrTargetSupport(caps) && !caps.is_software_rasterizer && ClassifyFeatureTier(caps) != FeatureTier::Basic) {
        const TextureFormat primary_hdr = SelectHdrTargetFormat(caps, false);
        if (!TryCreateHdPipelines(device, shaders, format, depth_fmt, primary_hdr, out)) {
            if (primary_hdr != TextureFormat::RGBA16Float && caps.supports_hdr_float) {
                (void)TryCreateHdPipelines(device, shaders, format, depth_fmt, TextureFormat::RGBA16Float, out);
            }
        }
    }
    return true;
}

template <class StateT> void AssignPipelineSet(StateT& state, PipelineSet& next, const CompiledSceneShaders& shaders) {
    state.pipelines = next.pipelines;
    state.mask_pipelines = {};
    state.ui_pipelines = next.ui_pipelines;
    state.ui_mask_pipelines = next.ui_mask_pipelines;
    state.hd_pipelines = next.hd_pipelines;
    state.hd_mask_pipelines = {};
    state.world_pipelines = {};
    state.world_hd_pipelines = {};
    state.world_shaders = ExtractWorldShaders(shaders);
    state.mask_shaders = ExtractMaskShaders(shaders);
    state.present_pipeline = next.present_pipeline;
    state.present_target_pipeline = next.present_target_pipeline;
    state.bloom_extract_pso = next.bloom_extract_pso;
    state.bloom_blur_pso = next.bloom_blur_pso;
    state.composite_pso = next.composite_pso;
    state.hd_pipelines_ready = next.hd_ready;
    if (next.hd_ready) {
        state.hdr_format = next.resolved_hdr_format;
    }
}

template <class StateT> [[nodiscard]] PipelineSet CollectPipelineSet(const StateT& state) noexcept {
    return PipelineSet{
        state.pipelines,        state.mask_pipelines,          state.ui_pipelines,      state.ui_mask_pipelines,
        state.hd_pipelines,     state.hd_mask_pipelines,       state.world_pipelines,   state.world_hd_pipelines,
        state.present_pipeline, state.present_target_pipeline, state.bloom_extract_pso, state.bloom_blur_pso,
        state.composite_pso,    state.hd_pipelines_ready,      state.hdr_format};
}

[[nodiscard]] bool ShouldRunHdPost(const sim::RenderFrameOutput& frame, const Hd2dPostConfig& effective_post,
                                   const rhi::DeviceCapabilities& caps, bool hd_ready) noexcept {
    if (!hd_ready || caps.is_software_rasterizer || rhi::ClassifyFeatureTier(caps) == rhi::FeatureTier::Basic ||
        !rhi::HasHdrTargetSupport(caps)) {
        return false;
    }
    const bool has_world = frame.camera.active || !frame.world_meshes.empty() || !frame.world_sprites.empty() ||
                           !frame.retained_mesh_draws.empty();
    if (!has_world) return false;
    return frame.environment.hd_lighting || frame.environment.tonemap != 0u || effective_post.bloom.enabled ||
           effective_post.vignette.enabled || effective_post.diorama_details;
}

} // namespace

Renderer::Impl::~Impl() {
    PipelineSet set = CollectPipelineSet(*this);
    DestroyPipelineSet(device, set);
    DestroyRetainedMeshBuffers();
    for (auto& [id, slot] : world_textures) {
        (void)id;
        if (slot.texture.handle) device.DestroyTexture(slot.texture.handle);
    }
    world_textures.clear();
    if (present_vb) {
        device.DestroyBuffer(present_vb);
        present_vb = {};
    }
    for (TextureHandle* th : {&scene_color, &depth, &hdr_color, &bloom_a, &bloom_b, &black_tex}) {
        if (*th) device.DestroyTexture(*th);
        *th = {};
    }
    if (window != nullptr) device.ReleaseWindow(rhi::WindowHandle{window});
}

bool Renderer::Impl::RebuildSwapchainFormatResources(TextureFormat next_format) {
    Str error;
    const auto shaders = CompileSceneShaders(filter, shader_cache, shader_dir, &error, jobs);
    if (!shaders) {
        last_shader_error = error.empty() ? Str{"shader compilation failed"} : std::move(error);
        return false;
    }
    PipelineSet next{};
    if (!CreateScenePipelines(device, *shaders, next_format, depth_format, caps, next)) {
        last_shader_error = "swapchain format pipeline rebuild failed";
        return false;
    }
    PipelineSet old = CollectPipelineSet(*this);
    DestroyPipelineSet(device, old);
    AssignPipelineSet(*this, next, *shaders);
    swapchain_format = next_format;
    if (scene_color) {
        device.DestroyTexture(scene_color);
        scene_color = {};
        scene_color_size = {};
    }
    RetireHdrTargets();
    InvalidateSceneColorCache();
    hdr_failed_extent = {};
    hdr_failed_need_bloom = false;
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
    m_impl->hdr_failed_need_bloom = false;
    if (!m_impl->post_config.bloom.enabled && !m_impl->post_config.vignette.enabled &&
        !m_impl->post_config.diorama_details) {
        m_impl->RetireHdrTargets();
    }
}

void Renderer::SetDisplayConfig(const DisplayConfig& config) noexcept {
    if (!m_impl) return;
    if (m_impl->display_config != config) {
        m_impl->display_config = config;
        m_impl->viewport_cache.Invalidate();
        m_impl->InvalidateSceneColorCache();
        m_impl->hdr_failed_extent = {};
        m_impl->hdr_failed_need_bloom = false;
    }
}

ViewportPlan Renderer::ResolveViewport(u32 width, u32 height, bool camera_allow_widescreen) const noexcept {
    DisplayInput in{};
    in.drawable_width = static_cast<i32>(width);
    in.drawable_height = static_cast<i32>(height);
    in.logical_width = static_cast<i32>(width);
    in.logical_height = static_cast<i32>(height);
    if (!m_impl) return ResolveViewportPlan(in, DisplayConfig{}, camera_allow_widescreen);
    return m_impl->viewport_cache.Resolve(in, m_impl->display_config, camera_allow_widescreen);
}

bool Renderer::Open(void* window, cstr font_path, PresentationFilter filter, cstr shader_override_dir,
                    core::JobSystem* jobs, cstr shader_cache_dir) {
    if (m_impl || Device::Backend() == RHIBackendKind::Null) return false;
    auto state = std::make_unique<Impl>();
    auto& device = state->device;
    if (!device.IsReady() || !state->atlas.Load(font_path)) return false;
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
    const auto shaders =
        CompileSceneShaders(filter, state->shader_cache, state->shader_dir, &state->last_shader_error, state->jobs);
    if (!shaders) return false;
    state->swapchain_format = device.SwapchainFormat(rhi::WindowHandle{window});
    state->hdr_format = SelectHdrTargetFormat(state->caps, false);
    PipelineSet set{};
    if (!CreateScenePipelines(device, *shaders, state->swapchain_format, state->depth_format, state->caps, set)) {
        return false;
    }
    AssignPipelineSet(*state, set, *shaders);
    state->linear = device.CreateSampler(MakeLinear2DSamplerDesc());
    state->nearest = device.CreateSampler(MakePixelSamplerDesc());
    state->anisotropy_enabled = false;
    if (!device.Valid(state->linear) || !device.Valid(state->nearest)) {
        return false;
    }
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
    Str error;
    const auto shaders = CompileSceneShaders(state.filter, state.shader_cache, next_dir, &error, state.jobs);
    if (!shaders) {
        state.last_shader_error = error.empty() ? Str{"shader compilation failed"} : std::move(error);
        return false;
    }
    PipelineSet next{};
    if (!CreateScenePipelines(state.device, *shaders, state.swapchain_format, state.depth_format, state.caps, next)) {
        state.last_shader_error = "pipeline creation failed";
        return false;
    }
    PipelineSet old = CollectPipelineSet(state);
    DestroyPipelineSet(state.device, old);
    AssignPipelineSet(state, next, *shaders);
    state.shader_dir = next_dir;
    state.InvalidateSceneColorCache();
    state.hdr_failed_extent = {};
    state.hdr_failed_need_bloom = false;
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

void Renderer::StepVisualFx(f32 dt_sec, Vec2 cam_delta_norm) noexcept {
    if (!m_impl || dt_sec <= 0.0f) return;
    m_impl->anim_time_sec += dt_sec;
    const bool had_fx = m_impl->visual_fx.ActiveLocalLightCount() > 0u ||
                        m_impl->visual_fx.ActiveImpactPulseCount() > 0u ||
                        m_impl->weather_particles.ActiveCount() > 0u ||
                        (m_impl->active_weather.enabled && m_impl->active_weather.intensity > 0.0f);
    m_impl->visual_fx.Step(dt_sec);
    m_impl->weather_particles.Step(dt_sec, m_impl->active_weather, cam_delta_norm.x, cam_delta_norm.y);
    if (had_fx || m_impl->weather_particles.ActiveCount() > 0u) {
        ++m_impl->fx_epoch;
        m_impl->InvalidateSceneColorCache();
    }
}

u64 Renderer::SceneColorCacheHits() const noexcept {
    return m_impl ? m_impl->scene_color_cache_hits : 0u;
}

u64 Renderer::SceneColorCacheMisses() const noexcept {
    return m_impl ? m_impl->scene_color_cache_misses : 0u;
}

bool Renderer::Draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path,
                    const sim::HostBridge* retained_bridge) {
    ENGINE_PROFILE_ZONE_NAMED("renderer_draw");
    if (!m_impl || (m_impl->window != nullptr && png_path != nullptr)) return false;
    auto& state = *m_impl;
    auto& device = state.device;
    state.active_env = frame.environment;
    const WeatherAtmosphere atmo = ResolveWeatherAtmosphere(frame.environment, state.post_config);
    const bool weather_active = atmo.intensity > 0.0f && atmo.preset != WeatherPreset::Clear;
    state.active_weather = weather_active ? MakeDefaultWeatherConfig(atmo.preset, atmo.intensity) : WeatherConfig{};
    state.weather_particles.SetVanillaDisabled(state.post_config.radiance_cascades == LightingQuality::Off &&
                                               state.post_config.soft_shadows == LightingQuality::Off &&
                                               !frame.environment.hd_lighting);
    state.hd_post_active = ShouldRunHdPost(frame, state.post_config, state.caps, state.hd_pipelines_ready) &&
                           device.Valid(state.composite_pso);
    const bool allow_wide = !frame.camera.active || frame.camera.allow_widescreen;

    // Offscreen / windowless capture path.
    if (state.window == nullptr) {
        if (width == 0u || height == 0u) return false;
        ViewportPlan plan = ResolveViewport(width, height, allow_wide);
        const UVec2 clamped = ClampRenderExtentToLimit(plan.render_extent, state.caps.max_texture_dim);
        if (clamped != plan.render_extent) {
            plan.render_extent = clamped;
            plan.uses_offscreen_target = true;
        }
        const auto cmd = device.BeginCommandList();
        if (!state.Prepare(cmd, frame, plan.render_extent, retained_bridge)) {
            (void)device.Submit(cmd);
            return false;
        }
        if (!state.offscreen.Resize(device, {width, height}, true)) {
            (void)device.Submit(cmd);
            return false;
        }
        if (!state.Render(cmd, state.offscreen.handle, {width, height}, plan, frame.clear_color)) return false;
        return png_path == nullptr || Capture(device, state.offscreen, png_path);
    }

    // Windowed path: acquire swapchain BEFORE Prepare(), handle ok+null (minimized) cleanly,
    // rebuild dependent targets/pipelines on format change, and recompute viewport from acquired extent.
    const auto cmd = device.BeginCommandList();
    TextureHandle target{};
    u32 swap_w = 0u;
    u32 swap_h = 0u;
    const bool acquired = device.AcquireSwapchainTexture(cmd, rhi::WindowHandle{state.window}, target, swap_w, swap_h);
    if (!acquired) {
        (void)device.Submit(cmd);
        return false;
    }
    if (!target || swap_w == 0u || swap_h == 0u) {
        (void)device.Submit(cmd);
        return true;
    }
    const TextureFormat current_fmt = device.SwapchainFormat(rhi::WindowHandle{state.window});
    if (current_fmt != state.swapchain_format) {
        if (!state.RebuildSwapchainFormatResources(current_fmt)) {
            (void)device.Submit(cmd);
            return false;
        }
        state.hd_post_active = ShouldRunHdPost(frame, state.post_config, state.caps, state.hd_pipelines_ready) &&
                               device.Valid(state.composite_pso);
    }
    ViewportPlan plan = ResolveViewport(swap_w, swap_h, allow_wide);
    const UVec2 clamped = ClampRenderExtentToLimit(plan.render_extent, state.caps.max_texture_dim);
    if (clamped != plan.render_extent) {
        plan.render_extent = clamped;
        plan.uses_offscreen_target = true;
    }
    if (!state.Prepare(cmd, frame, plan.render_extent, retained_bridge)) {
        (void)device.Submit(cmd);
        return false;
    }
    return state.Render(cmd, target, {swap_w, swap_h}, plan, frame.clear_color);
}

void Renderer::DrainRetiredMeshes(sim::HostBridge& bridge) noexcept {
    if (m_impl) {
        m_impl->DrainRetiredMeshes(bridge);
    } else {
        bridge.retired_mesh_ids.clear();
    }
}

} // namespace client
