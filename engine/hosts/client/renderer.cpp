#include <engine/core/profile.hpp>

#include "renderer/internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <tuple>
#include <vector>

namespace engine::client {

using namespace detail;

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
    BufferHandle static_buffer{};
    usize static_capacity = 0;

    ~Impl() {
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

    bool prepare(const sim::RenderFrameOutput& frame, UVec2 size) {
        device.begin_upload_batch();
        while (images.size() > frame.images.size()) {
            device.destroy_texture(images.back().handle);
            images.pop_back();
        }
        images.resize(frame.images.size());
        for (usize i = 0; i < images.size(); ++i) {
            if (!images[i].upload(device, frame.images[i])) {
                (void)device.end_upload_batch();
                return false;
            }
        }
        if (!scene.geometry(frame, images)) {
            (void)device.end_upload_batch();
            return false;
        }
        scene.captions.resize(frame.labels.size());
        for (usize i = 0; i < frame.labels.size(); ++i) {
            if (!scene.label(atlas, frame.labels[i], size, scene.captions[i])) {
                (void)device.end_upload_batch();
                return false;
            }
        }
        // A movie decoder can begin with a clear-only frame before the first picture.
        if (scene.vertices.empty() && scene.static_vertices.empty()) return device.end_upload_batch();
        if (!atlas.upload(device)) {
            (void)device.end_upload_batch();
            return false;
        }
        std::ranges::sort(scene.batches, {}, [](const Batch& batch) {
            return std::tuple{batch.layer, !batch.depth_write, !batch.use_static_vb, batch.start};
        });

        if (!scene.static_vertices.empty() && scene.static_vb_dirty) {
            const auto static_bytes = std::as_bytes(std::span{scene.static_vertices});
            if (static_bytes.size() > std::numeric_limits<u32>::max()) {
                (void)device.end_upload_batch();
                return false;
            }
            if (static_bytes.size() > static_capacity) {
                if (static_buffer) device.destroy_buffer(static_buffer);
                static_capacity = std::min<usize>(std::bit_ceil(static_bytes.size()), std::numeric_limits<u32>::max());
                static_buffer = device.create_buffer({static_capacity, sizeof(Vertex), "scene_static"});
            }
            if (!device.upload_buffer(static_buffer, static_bytes)) {
                (void)device.end_upload_batch();
                return false;
            }
            scene.static_vb_dirty = false;
        }

        if (!scene.vertices.empty()) {
            const auto bytes = std::as_bytes(std::span{scene.vertices});
            if (bytes.size() > std::numeric_limits<u32>::max()) {
                (void)device.end_upload_batch();
                return false;
            }
            if (bytes.size() > capacity) {
                if (buffer) device.destroy_buffer(buffer);
                capacity = std::min<usize>(std::bit_ceil(bytes.size()), std::numeric_limits<u32>::max());
                buffer = device.create_buffer({capacity, sizeof(Vertex), "scene"});
            }
            if (!device.upload_buffer(buffer, bytes)) {
                (void)device.end_upload_batch();
                return false;
            }
        }
        return device.end_upload_batch();
    }

    [[nodiscard]] PipelineHandle pipeline_for(sim::BlendMode blend, bool depth_test, bool depth_write,
                                              bool solid_flash) const noexcept {
        return pipelines[pipeline_index(to_rhi_blend(blend), depth_test, depth_write, solid_flash)];
    }

    bool render(CommandListHandle cmd, TextureHandle target, UVec2 extent, Vec4 clear) {
        if (!ensure_depth(extent)) return false;
        const std::array targets{target};
        device.cmd_begin_pass(cmd, {"scene", targets, depth, true, clear, true, 1.0f});
        PipelineHandle bound_pipeline{};
        bool custom_viewport = false;
        const Viewport full_viewport{0.0f, 0.0f, static_cast<f32>(extent.x), static_cast<f32>(extent.y), 0.0f, 1.0f};
        bool bound = true;
        for (const auto& batch : scene.batches) {
            if (batch.count == 0) continue;
            const PipelineHandle desired =
                batch.present_image ? present_pipeline
                                    : pipeline_for(batch.blend, batch.depth_test, batch.depth_write, batch.solid_flash);
            if (desired != bound_pipeline) {
                device.cmd_bind_pipeline(cmd, desired);
                bound_pipeline = desired;
            }
            if (batch.present_image) {
                const Viewport vp{std::round(batch.viewport_rect.x * static_cast<f32>(extent.x)),
                                  std::round(batch.viewport_rect.y * static_cast<f32>(extent.y)),
                                  std::max(1.0f, std::round(batch.viewport_rect.z * static_cast<f32>(extent.x))),
                                  std::max(1.0f, std::round(batch.viewport_rect.w * static_cast<f32>(extent.y))),
                                  0.0f,
                                  1.0f};
                device.cmd_set_viewport(cmd, vp);
                custom_viewport = true;
            } else if (custom_viewport) {
                device.cmd_set_viewport(cmd, full_viewport);
                custom_viewport = false;
            }
            const auto texture = batch.image ? batch.image : atlas.texture.handle;
            const auto sampler = (batch.image && !batch.present_image) ? nearest : linear;
            bound = device.cmd_bind_fragment_sampler(cmd, texture, sampler);
            if (!bound) break;
            const BufferHandle vb = batch.use_static_vb ? static_buffer : buffer;
            device.cmd_bind_vertex_buffer(cmd, vb, 0, static_cast<u32>(batch.start * sizeof(Vertex)));
            device.cmd_draw(cmd, static_cast<u32>(batch.count));
        }
        device.cmd_end_pass(cmd);
        const auto stats = device.submit(cmd);
        return bound && stats.pass_count > 0 &&
               ((scene.vertices.empty() && scene.static_vertices.empty()) || stats.draw_calls > 0);
    }
};

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

usize Renderer::quad_capacity() noexcept {
    // The device accepts a 32-bit vertex buffer byte count. One quad expands
    // into two triangles, independent of resolution and screen coverage.
    return std::numeric_limits<u32>::max() / (6 * sizeof(Vertex));
}

bool Renderer::open(void* window, cstr font_path, PresentationFilter filter) {
    const RhiBackendKind backend_kind = Device::backend();
    if (impl_ || (backend_kind != RhiBackendKind::SdlGpu && backend_kind != RhiBackendKind::Bgfx)) return false;
    auto state = std::make_unique<Impl>();
    auto& device = state->device;
    if (!device.is_ready() || !state->atlas.load(font_path)) return false;
    if (window != nullptr && !device.claim_window(window)) return false;
    state->window = window;
    const auto shaders = compile_scene_shaders(backend_kind, filter);
    if (!shaders) return false;
    const TextureFormat format = device.swapchain_format(window);
    constexpr std::array blends{BlendState::Alpha, BlendState::Additive, BlendState::Subtractive};
    for (const BlendState blend : blends) {
        for (const bool dt : {false, true}) {
            for (const bool dw : {false, true}) {
                for (const bool flash : {false, true}) {
                    const PipelineHandle pso = create_pipeline(device, *shaders, format, blend, dt, dw, flash);
                    if (!device.valid(pso)) return false;
                    state->pipelines[pipeline_index(blend, dt, dw, flash)] = pso;
                }
            }
        }
    }
    state->present_pipeline = create_pipeline(device, *shaders, format, BlendState::Alpha, false, false, false, true);
    if (!device.valid(state->present_pipeline)) return false;
    state->linear = device.create_sampler({});
    state->nearest = device.create_sampler({false, false});
    if (!device.valid(state->linear) || !device.valid(state->nearest)) return false;
    const cstr backend_label = backend_kind == RhiBackendKind::Bgfx ? "bgfx driver=" : "SDL_GPU driver=";
    std::cout << backend_label << device.driver_name() << (window ? " swapchain" : " offscreen") << '\n';
    impl_ = std::move(state);
    return true;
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

} // namespace engine::client
