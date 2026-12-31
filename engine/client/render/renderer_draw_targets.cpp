#include <engine/core/memory/arena.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <vector>

namespace client {

using namespace rhi;
using namespace internal;

void Renderer::Impl::RetireHdrTargets() noexcept {
    for (TextureHandle* th : {&hdr_color, &hdr_lit, &scene_receiver, &shadow_mask, &shadow_atlas, &shadow_atlas_depth,
                              &rc_c0, &rc_c1, &bloom_a, &bloom_b}) {
        if (*th) {
            device.DestroyTexture(*th);
            *th = {};
        }
    }
    hdr_size = {};
    rc_grid_size = {};
    bloom_size = {};
    shadow_atlas_size = 0u;
    InvalidateSceneColorCache();
}

void Renderer::Impl::RetireOffscreenTargets() noexcept {
    for (TextureHandle* th : {&scene_color, &depth}) {
        if (*th) {
            device.DestroyTexture(*th);
            *th = {};
        }
    }
    scene_color_size = {};
    depth_size = {};
    InvalidateSceneColorCache();
}

bool Renderer::Impl::EnsureSceneColor(UVec2 extent) {
    if (scene_color && scene_color_size == extent && scene_color_format == swapchain_format) return true;
    InvalidateSceneColorCache();
    if (scene_color) {
        device.DestroyTexture(scene_color);
        scene_color = {};
    }
    scene_color = device.CreateTexture({extent.x, extent.y, 1u, swapchain_format, "scene_color", true, true});
    if (!device.Valid(scene_color)) {
        scene_color = {};
        scene_color_size = {};
        return false;
    }
    scene_color_size = extent;
    scene_color_format = swapchain_format;
    return true;
}

bool Renderer::Impl::EnsurePresentVertexBuffer() {
    if (present_vb) return true;
    const auto tri = core::FullscreenTriangle();
    std::array<Vertex, core::kFullscreenTriangleVertexCount> verts{};
    for (usize i = 0u; i < tri.size(); ++i) {
        verts[i] = Vertex{Vec3{tri[i].x, tri[i].y, 0.0f}, Vec2{tri[i].u, tri[i].v}, Vec4{1.0f}};
    }
    const auto bytes = std::as_bytes(std::span{verts});
    present_vb = device.CreateBuffer({bytes.size(), sizeof(Vertex), "present_fullscreen_vb"});
    if (!device.Valid(present_vb)) return false;
    if (!device.UploadBuffer(present_vb, bytes)) {
        device.DestroyBuffer(present_vb);
        present_vb = {};
        return false;
    }
    return true;
}

bool Renderer::Impl::EnsureDepth(UVec2 extent) {
    if (depth && depth_size == extent) return true;
    if (depth) {
        device.DestroyTexture(depth);
        depth = {};
    }
    const bool sampled_depth = (depth_format == TextureFormat::D32Float && caps.supports_sampled_depth);
    depth = device.CreateTexture({extent.x, extent.y, 1u, depth_format, "scene_depth", false, sampled_depth});
    if (!device.Valid(depth)) {
        depth = {};
        depth_size = {};
        return false;
    }
    depth_size = extent;
    return true;
}

bool Renderer::Impl::EnsureBlackTexture() {
    if (black_tex) return true;
    black_tex = device.CreateTexture({1u, 1u, 1u, TextureFormat::RGBA8Unorm, "black_tex", false, true});
    if (!device.Valid(black_tex)) {
        black_tex = {};
        return false;
    }
    const std::array<byte, 4> zeros{};
    return device.UploadTextureRgba8(black_tex, ByteSpan{zeros});
}

namespace {

void DestroyTextureSlots(Device& device, std::initializer_list<TextureHandle*> slots) noexcept {
    for (TextureHandle* th : slots) {
        if (*th) {
            device.DestroyTexture(*th);
            *th = {};
        }
    }
}

void TryCreateRcTargets(Device& device, const DeviceCapabilities& caps, UVec2 extent, TextureHandle& rc_c0,
                        TextureHandle& rc_c1, UVec2& rc_grid_size) {
    rc_grid_size = {};
    if (!caps.supports_compute) return;
    const UVec2 rc_ext{std::max(1u, extent.x / 2u), std::max(1u, extent.y / 2u)};
    rc_c0 = device.CreateTexture(
        TextureDesc{rc_ext.x, rc_ext.y, 1u, TextureFormat::RGBA16Float, "rc_c0", false, true, true, false});
    rc_c1 = device.CreateTexture(
        TextureDesc{rc_ext.x, rc_ext.y, 1u, TextureFormat::RGBA16Float, "rc_c1", false, true, true, false});
    if (device.Valid(rc_c0) && device.Valid(rc_c1)) {
        rc_grid_size = rc_ext;
        return;
    }
    DestroyTextureSlots(device, {&rc_c0, &rc_c1});
}

} // namespace

bool Renderer::Impl::EnsureHdrTargets(UVec2 extent, bool need_bloom) {
    if (hdr_failed_extent == extent && hdr_failed_need_bloom == need_bloom) return false;
    auto fail_and_latch = [&]() noexcept {
        RetireHdrTargets();
        hdr_failed_extent = extent;
        hdr_failed_need_bloom = need_bloom;
        return false;
    };
    if (!black_tex) return fail_and_latch();
    if (!hdr_color || !hdr_lit || !scene_receiver || hdr_size != extent) {
        DestroyTextureSlots(device, {&hdr_color, &hdr_lit, &scene_receiver, &shadow_mask, &rc_c0, &rc_c1});
        hdr_color = device.CreateTexture({extent.x, extent.y, 1u, hdr_format, "hdr_color", true, true});
        hdr_lit = device.CreateTexture({extent.x, extent.y, 1u, hdr_format, "hdr_lit", true, true});
        scene_receiver =
            device.CreateTexture({extent.x, extent.y, 1u, TextureFormat::RGBA16Float, "scene_receiver", true, true});
        if (!device.Valid(hdr_color) || !device.Valid(hdr_lit) || !device.Valid(scene_receiver)) {
            return fail_and_latch();
        }
        hdr_size = extent;
        TryCreateRcTargets(device, caps, extent, rc_c0, rc_c1, rc_grid_size);
    }
    if (!need_bloom) {
        DestroyTextureSlots(device, {&bloom_a, &bloom_b});
        bloom_size = {};
        hdr_failed_extent = {};
        return true;
    }
    const u32 divisor = ResolveBloomDownsampleDivisor(caps);
    const UVec2 bloom_extent{std::max(1u, extent.x / divisor), std::max(1u, extent.y / divisor)};
    if (!bloom_a || !bloom_b || bloom_size != bloom_extent) {
        DestroyTextureSlots(device, {&bloom_a, &bloom_b});
        bloom_a = device.CreateTexture({bloom_extent.x, bloom_extent.y, 1u, hdr_format, "bloom_a", true, true});
        bloom_b = device.CreateTexture({bloom_extent.x, bloom_extent.y, 1u, hdr_format, "bloom_b", true, true});
        if (!device.Valid(bloom_a) || !device.Valid(bloom_b)) return fail_and_latch();
        bloom_size = bloom_extent;
    }
    hdr_failed_extent = {};
    return true;
}

bool Renderer::Impl::EnsureShadowAtlas(u32 resolution) {
    const u32 target_dim = std::clamp(resolution, 256u, std::max(256u, caps.max_texture_dim));
    const bool want_depth = caps.supports_sampled_depth && device.Valid(shadow_atlas_pso);
    const bool want_r32 = !want_depth && caps.supports_r32_float && device.Valid(shadow_atlas_r32_pso);
    if (!want_depth && !want_r32) return false;
    if (shadow_atlas && shadow_atlas_size == target_dim && shadow_atlas_is_depth == want_depth &&
        (want_depth || shadow_atlas_depth)) {
        return true;
    }
    DestroyTextureSlots(device, {&shadow_atlas, &shadow_atlas_depth});
    shadow_atlas_size = 0u;
    if (want_depth) {
        shadow_atlas = device.CreateTexture(
            TextureDesc{target_dim, target_dim, 1u, TextureFormat::D32Float, "shadow_atlas", false, true});
        if (!device.Valid(shadow_atlas)) {
            shadow_atlas = {};
            return false;
        }
        shadow_atlas_is_depth = true;
    } else {
        shadow_atlas = device.CreateTexture(
            TextureDesc{target_dim, target_dim, 1u, TextureFormat::R32Float, "shadow_atlas_r32", true, true});
        shadow_atlas_depth = device.CreateTexture(
            TextureDesc{target_dim, target_dim, 1u, depth_format, "shadow_atlas_depth", false, false});
        if (!device.Valid(shadow_atlas) || !device.Valid(shadow_atlas_depth)) {
            DestroyTextureSlots(device, {&shadow_atlas, &shadow_atlas_depth});
            return false;
        }
        shadow_atlas_is_depth = false;
    }
    shadow_atlas_size = target_dim;
    return true;
}

bool Renderer::Impl::SyncImages(Span<const sim::RenderImage> frame_images) {
    while (images.size() > frame_images.size()) {
        device.DestroyTexture(images.back().handle);
        images.pop_back();
    }
    images.resize(frame_images.size());
    for (usize i = 0u; i < images.size(); ++i) {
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
    core::ScratchGuard scratch = core::AcquireScratch();
    u32* scratch_ptr = scratch.Arena().AllocNoZero<u32>(index_count);
    std::vector<u32> fallback_indices{};
    MutSpan<u32> indices{};
    if (scratch_ptr != nullptr) {
        indices = MutSpan<u32>{scratch_ptr, index_count};
    } else {
        fallback_indices.resize(index_count);
        indices = MutSpan<u32>{fallback_indices};
    }
    if (core::FillQuadIndices<u32>(indices, next_quads, 0u, core::QuadOrder::LoopCCW) != index_count) return false;
    if (quad_index_buffer) device.DestroyBuffer(quad_index_buffer);
    quad_index_buffer = device.CreateBuffer({byte_size, sizeof(u32), "scene_quad_ib", BufferUsage::Index});
    if (!device.Valid(quad_index_buffer)) {
        quad_index_capacity_quads = 0u;
        return false;
    }
    if (!device.UploadBuffer(quad_index_buffer, std::as_bytes(indices))) {
        device.DestroyBuffer(quad_index_buffer);
        quad_index_buffer = {};
        quad_index_capacity_quads = 0u;
        return false;
    }
    quad_index_capacity_quads = next_quads;
    return true;
}

void Renderer::Impl::DestroyRetainedMeshBuffers() noexcept {
    for (auto& [id, gpu] : retained_gpu_meshes) {
        (void)id;
        if (gpu.vb) device.DestroyBuffer(gpu.vb);
        if (gpu.ib) device.DestroyBuffer(gpu.ib);
    }
    retained_gpu_meshes.clear();
}

void Renderer::Impl::DrainRetiredMeshes(sim::HostBridge& bridge) noexcept {
    try {
        for (const u64 id : bridge.retired_mesh_ids) {
            if (const auto it = retained_gpu_meshes.find(id); it != retained_gpu_meshes.end()) {
                if (it->second.vb) device.DestroyBuffer(it->second.vb);
                if (it->second.ib) device.DestroyBuffer(it->second.ib);
                retained_gpu_meshes.erase(it);
            }
        }
    } catch (...) {
        bridge.retired_mesh_ids.clear();
        return;
    }
    bridge.retired_mesh_ids.clear();
}

bool Renderer::Impl::UploadRetainedMesh(u64 handle, const sim::SceneMesh& mesh) {
    if (mesh.vertices.empty()) return true;
    FillRetainedMeshVertices(mesh, retained_upload_verts);
    const auto vbytes = std::as_bytes(std::span{retained_upload_verts});
    if (vbytes.size() > kMaxBufferBytes) return false;
    BufferHandle vb = device.CreateBuffer({vbytes.size(), sizeof(Vertex), "world_retained_vb"});
    if (!device.Valid(vb)) return false;
    if (!device.UploadBuffer(vb, vbytes)) {
        device.DestroyBuffer(vb);
        return false;
    }
    BufferHandle ib{};
    const bool has_indices = !mesh.indices.empty();
    if (has_indices) {
        const auto ibytes = std::as_bytes(std::span{mesh.indices});
        if (ibytes.size() > kMaxBufferBytes) {
            device.DestroyBuffer(vb);
            return false;
        }
        ib = device.CreateBuffer({ibytes.size(), sizeof(u32), "world_retained_ib", BufferUsage::Index});
        if (!device.Valid(ib) || !device.UploadBuffer(ib, ibytes)) {
            if (ib) device.DestroyBuffer(ib);
            device.DestroyBuffer(vb);
            return false;
        }
    }
    retained_gpu_meshes.emplace(handle, GpuRetainedMesh{
                                            vb,
                                            ib,
                                            static_cast<u32>(mesh.vertices.size()),
                                            static_cast<u32>(mesh.indices.size()),
                                            mesh.texture_id,
                                            mesh.brightmap_id,
                                            static_cast<i32>(mesh.layer),
                                            mesh.blend,
                                            mesh.depth_test,
                                            mesh.depth_write,
                                            mesh.flash,
                                            has_indices,
                                        });
    return true;
}

bool Renderer::Impl::SyncRetainedMeshes(const sim::RenderFrameOutput& frame, const sim::HostBridge* retained_bridge) {
    if (retained_bridge == nullptr || frame.retained_mesh_draws.empty()) return true;
    return std::ranges::all_of(frame.retained_mesh_draws, [&](const sim::RetainedMeshDrawCmd& draw) {
        if (draw.mesh_handle == 0u || retained_gpu_meshes.contains(draw.mesh_handle)) return true;
        const auto it = retained_bridge->retained_meshes.find(draw.mesh_handle);
        return it == retained_bridge->retained_meshes.end() || UploadRetainedMesh(draw.mesh_handle, it->second);
    });
}

} // namespace client
