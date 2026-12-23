#include <engine/base/profile.hpp>
#include <engine/client/nextgen_pipeline.hpp>

#include "renderer/impl.hpp"

#include <array>
#include <iostream>
#include <memory>
#include <utility>

namespace client {

using namespace detail;

namespace {

constexpr usize kScenePipelineCount = 24u;

void DestroyPipelines(Device& device, std::array<PipelineHandle, kScenePipelineCount>& pipelines,
                      PipelineHandle& present_pipeline) {
    for (PipelineHandle& pso : pipelines) {
        if (pso) {
            device.DestroyPipeline(pso);
            pso = {};
        }
    }
    if (present_pipeline) {
        device.DestroyPipeline(present_pipeline);
        present_pipeline = {};
    }
}

bool CreateScenePipelines(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
                          std::array<PipelineHandle, kScenePipelineCount>& pipelines,
                          PipelineHandle& present_pipeline) {
    constexpr std::array kBlends{BlendState::Alpha, BlendState::Additive, BlendState::Subtractive};
    for (const BlendState blend : kBlends) {
        for (const bool dt : {false, true}) {
            for (const bool dw : {false, true}) {
                for (const bool flash : {false, true}) {
                    const PipelineHandle pso = CreatePipeline(device, shaders, format, blend, dt, dw, flash);
                    if (!device.Valid(pso)) {
                        DestroyPipelines(device, pipelines, present_pipeline);
                        return false;
                    }
                    pipelines[PipelineIndex(blend, dt, dw, flash)] = pso;
                }
            }
        }
    }
    present_pipeline = CreatePipeline(device, shaders, format, BlendState::Alpha, false, false, false, true);
    if (!device.Valid(present_pipeline)) {
        DestroyPipelines(device, pipelines, present_pipeline);
        return false;
    }
    return true;
}

} // namespace

Renderer::Impl::~Impl() {
    DestroyPipelines(device, pipelines, present_pipeline);
    for (auto& [id, slot] : world_textures) {
        (void)id;
        if (slot.texture.handle) device.DestroyTexture(slot.texture.handle);
    }
    world_textures.clear();
    if (depth) device.DestroyTexture(depth);
    if (window != nullptr) device.ReleaseWindow(window);
}

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

usize Renderer::QuadCapacity() noexcept {
    // The device accepts 32-bit vertex and index buffer byte counts. One quad emits
    // 4 shared vertices and draws 6 uint32 indices from the shared index buffer.
    return kMaxIndexedQuadCapacity;
}

bool Renderer::Open(void* window, cstr font_path, PresentationFilter filter, cstr shader_override_dir,
                    core::JobSystem* jobs) {
    if (m_impl || Device::Backend() != RHIBackendKind::SDLGPU) return false;
    auto state = std::make_unique<Impl>();
    auto& device = state->device;
    if (!device.IsReady() || !state->atlas.Load(font_path)) return false;
    if (window != nullptr && !device.ClaimWindow(window)) return false;
    state->window = window;
    state->filter = filter;
    state->shader_dir = shader_override_dir != nullptr ? Str{shader_override_dir} : Str{};
    state->jobs = jobs;
    const auto shaders =
        CompileSceneShaders(filter, state->shader_cache, state->shader_dir, &state->last_shader_error, state->jobs);
    if (!shaders) return false;
    state->swapchain_format = device.SwapchainFormat(window);
    if (!CreateScenePipelines(device, *shaders, state->swapchain_format, state->pipelines, state->present_pipeline)) {
        return false;
    }
    state->caps = Device::Capabilities();
    state->linear = device.CreateSampler(MakeWorldSamplerDesc(state->caps));
    state->nearest = device.CreateSampler(MakePixelSamplerDesc());
    state->anisotropy_enabled = state->caps.supports_anisotropy;
    if (!device.Valid(state->linear) || !device.Valid(state->nearest)) {
        return false;
    }
    state->last_shader_error.clear();
    std::cout << "SDL_GPU driver=" << device.DriverName() << (window ? " swapchain" : " offscreen") << '\n';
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
    std::array<PipelineHandle, kScenePipelineCount> next_pipelines{};
    PipelineHandle next_present{};
    if (!CreateScenePipelines(state.device, *shaders, state.swapchain_format, next_pipelines, next_present)) {
        state.last_shader_error = "pipeline creation failed";
        return false;
    }
    DestroyPipelines(state.device, state.pipelines, state.present_pipeline);
    state.pipelines = next_pipelines;
    state.present_pipeline = next_present;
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

bool Renderer::AnisotropyEnabled() const noexcept {
    return m_impl && m_impl->anisotropy_enabled;
}

bool Renderer::Draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path) {
    ENGINE_PROFILE_ZONE_NAMED("renderer_draw");
    if (!m_impl || width == 0 || height == 0 || (m_impl->window != nullptr && png_path != nullptr)) return false;
    auto& state = *m_impl;
    if (!state.Prepare(frame, {width, height})) return false;
    auto& device = state.device;
    if (state.window == nullptr) {
        if (!state.offscreen.resize(device, {width, height}, true)) return false;
        if (!state.Render(device.BeginCommandList(), state.offscreen.handle, {width, height}, frame.clear_color))
            return false;
        return png_path == nullptr || Capture(device, state.offscreen, png_path);
    }
    const auto cmd = device.BeginCommandList();
    TextureHandle target{};
    const bool acquired = device.AcquireSwapchainTexture(cmd, state.window, target, width, height);
    if (!acquired || !target) {
        (void)device.Submit(cmd);
        return acquired;
    }
    return state.Render(cmd, target, {width, height}, frame.clear_color);
}

} // namespace client
