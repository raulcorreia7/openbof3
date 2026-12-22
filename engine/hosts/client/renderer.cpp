#include <engine/base/profile.hpp>
#include <engine/slang/shader_compiler.hpp>

#include "renderer/internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <tuple>
#include <vector>

namespace client {

using namespace detail;

namespace {

[[nodiscard]] Viewport compute_present_viewport(Vec4 rect, UVec2 extent) noexcept {
    const f32 w = static_cast<f32>(extent.x);
    const f32 h = static_cast<f32>(extent.y);
    return {std::round(rect.x * w),
            std::round(rect.y * h),
            std::max(1.0f, std::round(rect.z * w)),
            std::max(1.0f, std::round(rect.w * h)),
            0.0f,
            1.0f};
}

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

[[nodiscard]] usize max_quad_batch_count(Span<const Batch> batches) noexcept {
    usize max_quads = 0u;
    for (const auto& batch : batches) {
        if (batch.indexed_quads) {
            max_quads = std::max(max_quads, batch.count / core::kQuadVertexCount);
        }
    }
    return max_quads;
}

} // namespace

struct Renderer::Impl {
    Device device;
    void* window = nullptr;
    std::array<PipelineHandle, 24> pipelines{};
    PipelineHandle present_pipeline{};
    SamplerHandle linear{};
    SamplerHandle nearest{};
    Texture offscreen;
    TextureHandle depth{};
    UVec2 depth_size{};
    GlyphAtlas atlas;
    Scene scene;
    std::vector<Texture> images;
    BufferHandle buffer{};
    usize capacity = 0;
    BufferHandle quad_buffer{};
    usize quad_capacity_bytes = 0;
    BufferHandle quad_index_buffer{};
    usize quad_index_capacity_quads = 0;
    BufferHandle static_buffer{};
    usize static_capacity = 0;
    PresentationFilter filter = PresentationFilter::Nearest;
    TextureFormat swapchain_format = TextureFormat::RGBA8Unorm;
    Str shader_dir;
    slang::ShaderCache shader_cache;
    core::JobSystem* jobs = nullptr;
    u64 shader_reload_count = 0;
    Str last_shader_error;

    ~Impl() {
        destroy_pipelines(device, pipelines, present_pipeline);
        if (depth) device.destroy_texture(depth);
        if (window != nullptr) device.release_window(window);
    }

    bool ensure_depth(UVec2 extent) {
        if (depth && depth_size == extent) return true;
        if (depth) device.destroy_texture(depth);
        depth_size = extent;
        depth = device.create_texture({extent.x, extent.y, 1u, TextureFormat::D32Float, "scene_depth", false, false});
        return device.valid(depth);
    }

    bool sync_images(Span<const sim::RenderImage> frame_images) {
        while (images.size() > frame_images.size()) {
            device.destroy_texture(images.back().handle);
            images.pop_back();
        }
        images.resize(frame_images.size());
        for (usize i = 0; i < images.size(); ++i) {
            if (!images[i].upload(device, frame_images[i])) return false;
        }
        return true;
    }

    bool upload_vertex_buffer(BufferHandle& target_buffer, usize& target_capacity, Span<const Vertex> verts,
                              cstr debug_name) {
        const auto bytes = std::as_bytes(std::span{verts});
        if (bytes.size() > kMaxBufferBytes) return false;
        if (bytes.size() > target_capacity) {
            if (target_buffer) device.destroy_buffer(target_buffer);
            target_capacity = std::min<usize>(std::bit_ceil(bytes.size()), kMaxBufferBytes);
            target_buffer = device.create_buffer({target_capacity, sizeof(Vertex), debug_name});
            if (!device.valid(target_buffer)) {
                target_capacity = 0u;
                return false;
            }
        }
        return device.upload_buffer(target_buffer, bytes);
    }

    bool ensure_quad_index_buffer(usize required_quads) {
        if (required_quads == 0u) return true;
        if (required_quads > kMaxQuadIndexCapacity) return false;
        if (required_quads <= quad_index_capacity_quads) return true;
        const usize next_quads = std::min<usize>(std::bit_ceil(required_quads), kMaxQuadIndexCapacity);
        const usize index_count = next_quads * core::kQuadTriangleIndexCount;
        const usize byte_size = index_count * sizeof(u32);
        std::vector<u32> indices(index_count);
        const usize written =
            core::fill_quad_indices<u32>(MutSpan<u32>{indices}, next_quads, 0u, core::QuadOrder::LoopCCW);
        if (written != index_count) return false;
        if (quad_index_buffer) device.destroy_buffer(quad_index_buffer);
        quad_index_buffer = device.create_buffer({byte_size, sizeof(u32), "scene_quad_ib", BufferUsage::Index});
        if (!device.valid(quad_index_buffer)) {
            quad_index_capacity_quads = 0u;
            return false;
        }
        if (!device.upload_buffer(quad_index_buffer, std::as_bytes(std::span{indices}))) {
            device.destroy_buffer(quad_index_buffer);
            quad_index_buffer = {};
            quad_index_capacity_quads = 0u;
            return false;
        }
        quad_index_capacity_quads = next_quads;
        return true;
    }

    bool prepare_uploads(const sim::RenderFrameOutput& frame, UVec2 size) {
        if (!sync_images(frame.images) || !scene.geometry(frame, images)) return false;
        scene.captions.resize(frame.labels.size());
        for (usize i = 0; i < frame.labels.size(); ++i) {
            if (!scene.label(atlas, frame.labels[i], size, scene.captions[i])) return false;
        }
        // A movie decoder can begin with a clear-only frame before the first picture.
        if (scene.empty()) return true;
        if (!atlas.upload(device)) return false;
        std::ranges::sort(scene.batches, {}, [](const Batch& batch) {
            return std::tuple{batch.layer, !batch.depth_write, !batch.use_static_vb, batch.order};
        });
        if (!scene.static_vertices.empty() && scene.static_vb_dirty) {
            if (!upload_vertex_buffer(static_buffer, static_capacity, scene.static_vertices, "scene_static")) {
                return false;
            }
            scene.static_vb_dirty = false;
        }
        if (!scene.vertices.empty()) {
            if (!upload_vertex_buffer(buffer, capacity, scene.vertices, "scene")) return false;
        }
        if (!scene.quad_vertices.empty()) {
            if (!upload_vertex_buffer(quad_buffer, quad_capacity_bytes, scene.quad_vertices, "scene_quads") ||
                !ensure_quad_index_buffer(max_quad_batch_count(scene.batches))) {
                return false;
            }
        }
        return true;
    }

    bool prepare(const sim::RenderFrameOutput& frame, UVec2 size) {
        device.begin_upload_batch();
        const bool ok = prepare_uploads(frame, size);
        const bool flushed = device.end_upload_batch();
        return ok && flushed;
    }

    [[nodiscard]] PipelineHandle pipeline_for(sim::BlendMode blend, bool depth_test, bool depth_write,
                                              bool solid_flash) const noexcept {
        return pipelines[pipeline_index(to_rhi_blend(blend), depth_test, depth_write, solid_flash)];
    }

    bool issue_batch_draw(CommandListHandle cmd, const Batch& batch, bool& index_buffer_bound) {
        if (batch.indexed_quads) {
            const usize quad_count = batch.count / core::kQuadVertexCount;
            const usize index_count = quad_count * core::kQuadTriangleIndexCount;
            if (index_count == 0u || index_count > kMaxBufferBytes) return false;
            device.cmd_bind_vertex_buffer(cmd, quad_buffer, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
            if (!index_buffer_bound) {
                if (!device.cmd_bind_index_buffer(cmd, quad_index_buffer, IndexFormat::Uint32, 0u)) return false;
                index_buffer_bound = true;
            }
            return device.cmd_draw_indexed(cmd, static_cast<u32>(index_count), 1u, 0u, 0);
        }
        const BufferHandle vb = batch.use_static_vb ? static_buffer : buffer;
        device.cmd_bind_vertex_buffer(cmd, vb, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
        device.cmd_draw(cmd, static_cast<u32>(batch.count));
        return true;
    }

    bool draw_batch(CommandListHandle cmd, const Batch& batch, UVec2 extent, const Viewport& full_viewport,
                    PipelineHandle& bound_pipeline, bool& custom_viewport, bool& index_buffer_bound) {
        const PipelineHandle desired =
            batch.present_image ? present_pipeline
                                : pipeline_for(batch.blend, batch.depth_test, batch.depth_write, batch.solid_flash);
        if (desired != bound_pipeline) {
            device.cmd_bind_pipeline(cmd, desired);
            bound_pipeline = desired;
        }
        if (batch.present_image) {
            device.cmd_set_viewport(cmd, compute_present_viewport(batch.viewport_rect, extent));
            custom_viewport = true;
        } else if (custom_viewport) {
            device.cmd_set_viewport(cmd, full_viewport);
            custom_viewport = false;
        }
        const auto texture = batch.image ? batch.image : atlas.texture.handle;
        const auto sampler = (batch.image && !batch.present_image) ? nearest : linear;
        if (!device.cmd_bind_fragment_sampler(cmd, texture, sampler)) return false;
        return issue_batch_draw(cmd, batch, index_buffer_bound);
    }

    bool render(CommandListHandle cmd, TextureHandle target, UVec2 extent, Vec4 clear) {
        if (!ensure_depth(extent)) return false;
        const std::array targets{target};
        device.cmd_begin_pass(cmd, {"scene", targets, depth, true, clear, true, 1.0f});
        PipelineHandle bound_pipeline{};
        bool custom_viewport = false;
        bool index_buffer_bound = false;
        const Viewport full_viewport{0.0f, 0.0f, static_cast<f32>(extent.x), static_cast<f32>(extent.y), 0.0f, 1.0f};
        bool bound = true;
        for (const auto& batch : scene.batches) {
            if (batch.count == 0u) continue;
            bound = draw_batch(cmd, batch, extent, full_viewport, bound_pipeline, custom_viewport, index_buffer_bound);
            if (!bound) break;
        }
        device.cmd_end_pass(cmd);
        const auto stats = device.submit(cmd);
        return bound && stats.pass_count > 0u && (scene.empty() || stats.draw_calls > 0u);
    }
};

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

[[nodiscard]] usize max_quad_batch_count(Span<const Batch> batches) noexcept {
    usize max_quads = 0u;
    for (const auto& batch : batches) {
        if (batch.indexed_quads) {
            max_quads = std::max(max_quads, batch.count / core::kQuadVertexCount);
        }
    }
    return max_quads;
}

} // namespace client
