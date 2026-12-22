#include <engine/base/profile.hpp>

#include "renderer/impl.hpp"

#include <array>
#include <iostream>
#include <memory>
#include <utility>

namespace client {

using namespace detail;

namespace {

void destroy_pipelines(Device& device, std::array<PipelineHandle, 24>& pipelines, PipelineHandle& present_pipeline) {
    for (PipelineHandle& pso : pipelines) {
        if (pso) {
            device.destroy_pipeline(pso);
            pso = {};
        }
    }
    if (present_pipeline) {
        device.destroy_pipeline(present_pipeline);
        present_pipeline = {};
    }
}

bool create_scene_pipelines(Device& device, const CompiledSceneShaders& shaders, TextureFormat format,
                            std::array<PipelineHandle, 24>& pipelines, PipelineHandle& present_pipeline) {
    constexpr std::array blends{BlendState::Alpha, BlendState::Additive, BlendState::Subtractive};
    for (const BlendState blend : blends) {
        for (const bool dt : {false, true}) {
            for (const bool dw : {false, true}) {
                for (const bool flash : {false, true}) {
                    const PipelineHandle pso = create_pipeline(device, shaders, format, blend, dt, dw, flash);
                    if (!device.valid(pso)) {
                        destroy_pipelines(device, pipelines, present_pipeline);
                        return false;
                    }
                    pipelines[pipeline_index(blend, dt, dw, flash)] = pso;
                }
            }
        }
    }
    present_pipeline = create_pipeline(device, shaders, format, BlendState::Alpha, false, false, false, true);
    if (!device.valid(present_pipeline)) {
        destroy_pipelines(device, pipelines, present_pipeline);
        return false;
    }
    return true;
}

} // namespace

Renderer::Impl::~Impl() {
    destroy_pipelines(device, pipelines, present_pipeline);
    if (depth) device.destroy_texture(depth);
    if (window != nullptr) device.release_window(window);
}

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

usize Renderer::quad_capacity() noexcept {
    // The device accepts 32-bit vertex and index buffer byte counts. One quad emits
    // 4 shared vertices and draws 6 uint32 indices from the shared index buffer.
    return kMaxIndexedQuadCapacity;
}

bool Renderer::open(void* window, cstr font_path, PresentationFilter filter, cstr shader_override_dir,
                    core::JobSystem* jobs) {
    if (impl_ || Device::backend() != RHIBackendKind::SDLGPU) return false;
    auto state = std::make_unique<Impl>();
    auto& device = state->device;
    if (!device.is_ready() || !state->atlas.load(font_path)) return false;
    if (window != nullptr && !device.claim_window(window)) return false;
    state->window = window;
    state->filter = filter;
    state->shader_dir = shader_override_dir != nullptr ? Str{shader_override_dir} : Str{};
    state->jobs = jobs;
    const auto shaders =
        compile_scene_shaders(filter, state->shader_cache, state->shader_dir, &state->last_shader_error, state->jobs);
    if (!shaders) return false;
    state->swapchain_format = device.swapchain_format(window);
    if (!create_scene_pipelines(device, *shaders, state->swapchain_format, state->pipelines, state->present_pipeline)) {
        return false;
    }
    state->linear = device.create_sampler({});
    state->nearest = device.create_sampler({false, false});
    if (!device.valid(state->linear) || !device.valid(state->nearest)) {
        return false;
    }
    state->last_shader_error.clear();
    std::cout << "SDL_GPU driver=" << device.driver_name() << (window ? " swapchain" : " offscreen") << '\n';
    impl_ = std::move(state);
    return true;
}

bool Renderer::reload_shaders(cstr shader_override_dir) {
    if (!impl_) return false;
    auto& state = *impl_;
    const Str next_dir = shader_override_dir != nullptr ? Str{shader_override_dir} : state.shader_dir;
    state.shader_cache.clear_memory_cache();
    Str error;
    const auto shaders = compile_scene_shaders(state.filter, state.shader_cache, next_dir, &error, state.jobs);
    if (!shaders) {
        state.last_shader_error = error.empty() ? Str{"shader compilation failed"} : std::move(error);
        return false;
    }
    std::array<PipelineHandle, 24> next_pipelines{};
    PipelineHandle next_present{};
    if (!create_scene_pipelines(state.device, *shaders, state.swapchain_format, next_pipelines, next_present)) {
        state.last_shader_error = "pipeline creation failed";
        return false;
    }
    destroy_pipelines(state.device, state.pipelines, state.present_pipeline);
    state.pipelines = next_pipelines;
    state.present_pipeline = next_present;
    state.shader_dir = next_dir;
    ++state.shader_reload_count;
    state.last_shader_error.clear();
    return true;
}

u64 Renderer::shader_reload_count() const noexcept {
    return impl_ ? impl_->shader_reload_count : 0u;
}

core::StrView Renderer::last_shader_error() const noexcept {
    return impl_ ? core::StrView{impl_->last_shader_error} : core::StrView{};
}

bool Renderer::draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path) {
    ENGINE_PROFILE_ZONE_NAMED("renderer_draw");
    if (!impl_ || width == 0 || height == 0 || (impl_->window != nullptr && png_path != nullptr)) return false;
    auto& state = *impl_;
    if (!state.prepare(frame, {width, height})) return false;
    auto& device = state.device;
    if (state.window == nullptr) {
        if (!state.offscreen.resize(device, {width, height}, true)) return false;
        if (!state.render(device.begin_command_list(), state.offscreen.handle, {width, height}, frame.clear_color))
            return false;
        return png_path == nullptr || capture(device, state.offscreen, png_path);
    }
    const auto cmd = device.begin_command_list();
    TextureHandle target{};
    const bool acquired = device.acquire_swapchain_texture(cmd, state.window, target, width, height);
    if (!acquired || !target) {
        (void)device.submit(cmd);
        return acquired;
    }
    return state.render(cmd, target, {width, height}, frame.clear_color);
}

} // namespace client
