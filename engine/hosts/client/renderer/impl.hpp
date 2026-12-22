#pragma once

#include <engine/slang/shader_compiler.hpp>

#include "internal.hpp"

#include <array>
#include <vector>

namespace client {

struct Renderer::Impl {
    detail::Device device;
    void* window = nullptr;
    std::array<detail::PipelineHandle, 24> pipelines{};
    detail::PipelineHandle present_pipeline{};
    detail::SamplerHandle linear{};
    detail::SamplerHandle nearest{};
    detail::Texture offscreen;
    detail::TextureHandle depth{};
    detail::UVec2 depth_size{};
    detail::GlyphAtlas atlas;
    detail::Scene scene;
    std::vector<detail::Texture> images;
    detail::BufferHandle buffer{};
    detail::usize capacity = 0;
    detail::BufferHandle quad_buffer{};
    detail::usize quad_capacity_bytes = 0;
    detail::BufferHandle quad_index_buffer{};
    detail::usize quad_index_capacity_quads = 0;
    detail::BufferHandle static_buffer{};
    detail::usize static_capacity = 0;
    PresentationFilter filter = PresentationFilter::Nearest;
    detail::TextureFormat swapchain_format = detail::TextureFormat::RGBA8Unorm;
    detail::Str shader_dir;
    slang::ShaderCache shader_cache;
    core::JobSystem* jobs = nullptr;
    detail::u64 shader_reload_count = 0;
    detail::Str last_shader_error;

    ~Impl();

    bool ensure_depth(detail::UVec2 extent);
    bool sync_images(detail::Span<const sim::RenderImage> frame_images);
    bool upload_vertex_buffer(detail::BufferHandle& target_buffer, detail::usize& target_capacity,
                              detail::Span<const detail::Vertex> verts, detail::cstr debug_name);
    bool ensure_quad_index_buffer(detail::usize required_quads);
    bool prepare_uploads(const sim::RenderFrameOutput& frame, detail::UVec2 size);
    bool prepare(const sim::RenderFrameOutput& frame, detail::UVec2 size);
    [[nodiscard]] detail::PipelineHandle pipeline_for(sim::BlendMode blend, bool depth_test, bool depth_write,
                                                      bool solid_flash) const noexcept;
    bool issue_batch_draw(detail::CommandListHandle cmd, const detail::Batch& batch, bool& index_buffer_bound);
    bool draw_batch(detail::CommandListHandle cmd, const detail::Batch& batch, detail::UVec2 extent,
                    const detail::Viewport& full_viewport, detail::PipelineHandle& bound_pipeline,
                    bool& custom_viewport, bool& index_buffer_bound);
    bool render(detail::CommandListHandle cmd, detail::TextureHandle target, detail::UVec2 extent, detail::Vec4 clear);
};

} // namespace client
