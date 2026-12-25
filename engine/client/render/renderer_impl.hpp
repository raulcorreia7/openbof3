#pragma once

#include <engine/client/hd2d_post.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include "renderer_internal.hpp"

#include <array>
#include <vector>

namespace client {

struct Renderer::Impl {
    detail::Device device;
    void* window = nullptr;
    std::array<detail::PipelineHandle, 24> pipelines{};
    std::array<detail::PipelineHandle, 24> hd_pipelines{};
    detail::PipelineHandle present_pipeline{};
    detail::PipelineHandle present_target_pipeline{};
    detail::PipelineHandle bloom_extract_pso{};
    detail::PipelineHandle bloom_blur_pso{};
    detail::PipelineHandle composite_pso{};
    detail::SamplerHandle linear{};
    detail::SamplerHandle nearest{};
    detail::Texture offscreen;
    detail::TextureHandle scene_color{};
    detail::TextureHandle depth{};
    detail::TextureHandle hdr_color{};
    detail::TextureHandle bloom_a{};
    detail::TextureHandle bloom_b{};
    detail::TextureHandle black_tex{};
    detail::UVec2 scene_color_size{};
    detail::UVec2 depth_size{};
    detail::UVec2 hdr_size{};
    detail::UVec2 bloom_size{};
    detail::GlyphAtlas atlas;
    detail::Scene scene;
    std::vector<detail::Texture> images;
    ankerl::unordered_dense::map<detail::u64, detail::WorldTextureSlot> world_textures;
    detail::BufferHandle buffer{};
    detail::usize capacity = 0;
    detail::BufferHandle present_vb{};
    detail::BufferHandle quad_buffer{};
    detail::usize quad_capacity_bytes = 0;
    detail::BufferHandle quad_index_buffer{};
    detail::usize quad_index_capacity_quads = 0;
    detail::BufferHandle static_buffer{};
    detail::usize static_capacity = 0;
    Hd2dPostConfig post_config{};
    DisplayConfig display_config{};
    mutable ViewportPlanCache viewport_cache{};
    sim::SceneEnvironment active_env{};
    bool hd_post_active = false;
    PresentationFilter filter = PresentationFilter::Nearest;
    detail::TextureFormat swapchain_format = detail::TextureFormat::RGBA8Unorm;
    detail::Str shader_dir;
    rhi::ShaderCache shader_cache;
    core::JobSystem* jobs = nullptr;
    detail::u64 shader_reload_count = 0;
    detail::Str last_shader_error;
    rhi::DeviceCapabilities caps{};
    bool anisotropy_enabled = false;

    ~Impl();

    bool EnsureSceneColor(detail::UVec2 extent);
    bool EnsureDepth(detail::UVec2 extent);
    bool EnsureHdrTargets(detail::UVec2 extent, bool need_bloom);
    bool EnsureBlackTexture();
    bool EnsurePresentVertexBuffer();
    bool SyncImages(detail::Span<const sim::RenderImage> frame_images);
    bool UploadVertexBuffer(detail::BufferHandle& target_buffer, detail::usize& target_capacity,
                            detail::Span<const detail::Vertex> verts, detail::cstr debug_name);
    bool EnsureQuadIndexBuffer(detail::usize required_quads);
    bool PrepareUploads(const sim::RenderFrameOutput& frame, detail::UVec2 size);
    bool Prepare(const sim::RenderFrameOutput& frame, detail::UVec2 size);
    [[nodiscard]] detail::PipelineHandle PipelineFor(sim::BlendMode blend, bool depth_test, bool depth_write,
                                                     bool solid_flash, bool hdr = false) const noexcept;
    bool IssueBatchDraw(detail::CommandListHandle cmd, const detail::Batch& batch, bool& index_buffer_bound);
    bool DrawBatch(detail::CommandListHandle cmd, const detail::Batch& batch, DisplayRectPx present_dst,
                   const detail::Viewport& full_viewport, detail::PipelineHandle& bound_pipeline, bool& custom_viewport,
                   bool& index_buffer_bound, bool hdr = false);
    bool RenderBatchRange(detail::CommandListHandle cmd, detail::UVec2 extent, DisplayRectPx present_dst, bool hdr,
                          bool only_world, bool only_ui);
    bool RenderBloomPasses(detail::CommandListHandle cmd);
    bool RenderCompositePass(detail::CommandListHandle cmd, detail::TextureHandle target, bool use_bloom);
    bool RenderHdPost(detail::CommandListHandle cmd, detail::TextureHandle target, detail::UVec2 extent,
                      detail::Vec4 clear);
    bool RenderPresentScalePass(detail::CommandListHandle cmd, detail::TextureHandle target, const ViewportPlan& plan);
    bool Render(detail::CommandListHandle cmd, detail::TextureHandle target, detail::UVec2 extent,
                const ViewportPlan& plan, detail::Vec4 clear);
};

} // namespace client
