#include "impl.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <tuple>
#include <vector>

namespace client {

using namespace detail;

namespace {

[[nodiscard]] Viewport ComputePresentViewport(Vec4 rect, UVec2 extent) noexcept {
    const f32 w = static_cast<f32>(extent.x);
    const f32 h = static_cast<f32>(extent.y);
    return {std::round(rect.x * w),
            std::round(rect.y * h),
            std::max(1.0f, std::round(rect.z * w)),
            std::max(1.0f, std::round(rect.w * h)),
            0.0f,
            1.0f};
}

[[nodiscard]] usize MaxQuadBatchCount(Span<const Batch> batches) noexcept {
    usize max_quads = 0u;
    for (const auto& batch : batches) {
        if (batch.indexed_quads) {
            max_quads = std::max(max_quads, batch.count / core::kQuadVertexCount);
        }
    }
    return max_quads;
}

} // namespace

bool Renderer::Impl::EnsureDepth(UVec2 extent) {
    if (depth && depth_size == extent) return true;
    if (depth) device.DestroyTexture(depth);
    depth_size = extent;
    depth = device.CreateTexture({extent.x, extent.y, 1u, TextureFormat::D32Float, "scene_depth", false, false});
    return device.Valid(depth);
}

bool Renderer::Impl::SyncImages(Span<const sim::RenderImage> frame_images) {
    while (images.size() > frame_images.size()) {
        device.DestroyTexture(images.back().handle);
        images.pop_back();
    }
    images.resize(frame_images.size());
    for (usize i = 0; i < images.size(); ++i) {
        if (!images[i].Upload(device, frame_images[i])) return false;
    }
    return true;
}

bool Renderer::Impl::UploadVertexBuffer(BufferHandle& target_buffer, usize& target_capacity, Span<const Vertex> verts,
                                        cstr debug_name) {
    const auto bytes = std::as_bytes(std::span{verts});
    if (bytes.size() > kMaxBufferBytes) return false;
    if (bytes.size() > target_capacity) {
        if (target_buffer) device.DestroyBuffer(target_buffer);
        target_capacity = std::min<usize>(std::bit_ceil(bytes.size()), kMaxBufferBytes);
        target_buffer = device.CreateBuffer({target_capacity, sizeof(Vertex), debug_name});
        if (!device.Valid(target_buffer)) {
            target_capacity = 0u;
            return false;
        }
    }
    return device.UploadBuffer(target_buffer, bytes);
}

bool Renderer::Impl::EnsureQuadIndexBuffer(usize required_quads) {
    if (required_quads == 0u) return true;
    if (required_quads > kMaxQuadIndexCapacity) return false;
    if (required_quads <= quad_index_capacity_quads) return true;
    const usize next_quads = std::min<usize>(std::bit_ceil(required_quads), kMaxQuadIndexCapacity);
    const usize index_count = next_quads * core::kQuadTriangleIndexCount;
    const usize byte_size = index_count * sizeof(u32);
    std::vector<u32> indices(index_count);
    const usize written = core::FillQuadIndices<u32>(MutSpan<u32>{indices}, next_quads, 0u, core::QuadOrder::LoopCCW);
    if (written != index_count) return false;
    if (quad_index_buffer) device.DestroyBuffer(quad_index_buffer);
    quad_index_buffer = device.CreateBuffer({byte_size, sizeof(u32), "scene_quad_ib", BufferUsage::Index});
    if (!device.Valid(quad_index_buffer)) {
        quad_index_capacity_quads = 0u;
        return false;
    }
    if (!device.UploadBuffer(quad_index_buffer, std::as_bytes(std::span{indices}))) {
        device.DestroyBuffer(quad_index_buffer);
        quad_index_buffer = {};
        quad_index_capacity_quads = 0u;
        return false;
    }
    quad_index_capacity_quads = next_quads;
    return true;
}

bool Renderer::Impl::PrepareUploads(const sim::RenderFrameOutput& frame, UVec2 size) {
    if (!SyncImages(frame.images) || !SyncWorldTextures(device, world_textures, frame.textures) ||
        !scene.Geometry(frame, images))
        return false;
    AppendWorldGeometry(scene, frame, size, world_textures);
    scene.captions.resize(frame.labels.size());
    for (usize i = 0; i < frame.labels.size(); ++i) {
        if (!scene.Label(atlas, frame.labels[i], size, scene.captions[i])) return false;
    }
    // A movie decoder can begin with a clear-only frame before the first picture.
    if (scene.empty()) return true;
    if (!atlas.Upload(device)) return false;
    std::ranges::sort(scene.batches, {}, [](const Batch& batch) {
        return std::tuple{batch.layer, !batch.depth_write, !batch.use_static_vb, batch.order};
    });
    if (!scene.static_vertices.empty() && scene.static_vb_dirty) {
        if (!UploadVertexBuffer(static_buffer, static_capacity, scene.static_vertices, "scene_static")) {
            return false;
        }
        scene.static_vb_dirty = false;
    }
    if (!scene.vertices.empty()) {
        if (!UploadVertexBuffer(buffer, capacity, scene.vertices, "scene")) return false;
    }
    if (!scene.quad_vertices.empty()) {
        if (!UploadVertexBuffer(quad_buffer, quad_capacity_bytes, scene.quad_vertices, "scene_quads") ||
            !EnsureQuadIndexBuffer(MaxQuadBatchCount(scene.batches))) {
            return false;
        }
    }
    return true;
}

bool Renderer::Impl::Prepare(const sim::RenderFrameOutput& frame, UVec2 size) {
    device.BeginUploadBatch();
    const bool ok = PrepareUploads(frame, size);
    const bool flushed = device.EndUploadBatch();
    return ok && flushed;
}

PipelineHandle Renderer::Impl::PipelineFor(sim::BlendMode blend, bool depth_test, bool depth_write,
                                           bool solid_flash) const noexcept {
    return pipelines[PipelineIndex(ToRhiBlend(blend), depth_test, depth_write, solid_flash)];
}

bool Renderer::Impl::IssueBatchDraw(CommandListHandle cmd, const Batch& batch, bool& index_buffer_bound) {
    if (batch.indexed_quads) {
        const usize quad_count = batch.count / core::kQuadVertexCount;
        const usize index_count = quad_count * core::kQuadTriangleIndexCount;
        if (index_count == 0u || index_count > kMaxBufferBytes) return false;
        device.CmdBindVertexBuffer(cmd, quad_buffer, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
        if (!index_buffer_bound) {
            if (!device.CmdBindIndexBuffer(cmd, quad_index_buffer, IndexFormat::Uint32, 0u)) return false;
            index_buffer_bound = true;
        }
        return device.CmdDrawIndexed(cmd, static_cast<u32>(index_count), 1u, 0u, 0);
    }
    const BufferHandle vb = batch.use_static_vb ? static_buffer : buffer;
    device.CmdBindVertexBuffer(cmd, vb, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
    device.CmdDraw(cmd, static_cast<u32>(batch.count));
    return true;
}

bool Renderer::Impl::DrawBatch(CommandListHandle cmd, const Batch& batch, UVec2 extent, const Viewport& full_viewport,
                               PipelineHandle& bound_pipeline, bool& custom_viewport, bool& index_buffer_bound) {
    const PipelineHandle desired =
        batch.present_image ? present_pipeline
                            : PipelineFor(batch.blend, batch.depth_test, batch.depth_write, batch.solid_flash);
    if (desired != bound_pipeline) {
        device.CmdBindPipeline(cmd, desired);
        bound_pipeline = desired;
    }
    if (batch.present_image) {
        device.CmdSetViewport(cmd, ComputePresentViewport(batch.viewport_rect, extent));
        custom_viewport = true;
    } else if (custom_viewport) {
        device.CmdSetViewport(cmd, full_viewport);
        custom_viewport = false;
    }
    const auto texture = batch.image ? batch.image : atlas.texture.handle;
    const auto sampler = (batch.image && !batch.present_image) ? nearest : linear;
    if (!device.CmdBindFragmentSampler(cmd, texture, sampler)) return false;
    return IssueBatchDraw(cmd, batch, index_buffer_bound);
}

bool Renderer::Impl::Render(CommandListHandle cmd, TextureHandle target, UVec2 extent, Vec4 clear) {
    if (!EnsureDepth(extent)) return false;
    const std::array targets{target};
    device.CmdBeginPass(cmd, {"scene", targets, depth, true, clear, true, 1.0f});
    PipelineHandle bound_pipeline{};
    bool custom_viewport = false;
    bool index_buffer_bound = false;
    const Viewport full_viewport{0.0f, 0.0f, static_cast<f32>(extent.x), static_cast<f32>(extent.y), 0.0f, 1.0f};
    bool bound = true;
    for (const auto& batch : scene.batches) {
        if (batch.count == 0u) continue;
        bound = DrawBatch(cmd, batch, extent, full_viewport, bound_pipeline, custom_viewport, index_buffer_bound);
        if (!bound) break;
    }
    device.CmdEndPass(cmd);
    const auto stats = device.Submit(cmd);
    return bound && stats.pass_count > 0u && (scene.empty() || stats.draw_calls > 0u);
}

} // namespace client
