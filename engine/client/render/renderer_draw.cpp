#include <engine/core/hash.hpp>
#include <engine/core/memory/arena.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <vector>

namespace client {

using namespace rhi;
using namespace internal;

namespace {

constexpr f32 kDefaultEmissiveGain = 2.5f;

[[nodiscard]] Viewport ComputePresentViewport(Vec4 rect, DisplayRectPx dst) noexcept {
    const f32 w = static_cast<f32>(std::max(1, dst.w));
    const f32 h = static_cast<f32>(std::max(1, dst.h));
    return {static_cast<f32>(dst.x) + std::round(rect.x * w),
            static_cast<f32>(dst.y) + std::round(rect.y * h),
            std::max(1.0f, std::round(rect.z * w)),
            std::max(1.0f, std::round(rect.w * h)),
            0.0f,
            1.0f};
}

[[nodiscard]] usize MaxQuadBatchCount(Span<const Batch> batches) noexcept {
    usize max_quads = 0u;
    for (const auto& batch : batches) {
        if (batch.indexed_quads && batch.retained_draw_idx == kInvalidRetainedDraw) {
            max_quads = std::max(max_quads, batch.count / core::kQuadVertexCount);
        }
    }
    return max_quads;
}

[[nodiscard]] bool BuildSceneCaptions(Scene& scene, GlyphAtlas& atlas, Span<const sim::RenderLabel> labels,
                                      UVec2 size) {
    scene.captions.resize(labels.size());
    for (usize i = 0; i < labels.size(); ++i) {
        if (!scene.Label(atlas, labels[i], size, scene.captions[i])) return false;
    }
    return true;
}

[[nodiscard]] bool NeedsStaticUpload(const Scene& scene) noexcept {
    return !scene.static_vertices.empty() && scene.static_vb_dirty;
}

struct SceneHdUniforms {
    Vec4 ambient_hd;
    Vec4 sun_emissive;
    Vec4 weather_fog;
};

struct BloomExtractUniforms {
    Vec4 threshold_texel;
};

struct BloomBlurUniforms {
    Vec4 step_scatter;
};

struct Hd2dCompositeUniforms {
    Vec4 tonemap;
    Vec4 bloom_vignette;
    Vec4 fade_flash;
    Vec4 output_params;
};

[[nodiscard]] SceneHdUniforms MakeSceneHdUniforms(const sim::SceneEnvironment& env, const SceneLocalLightBlock& lights,
                                                  bool brightmap_active) noexcept {
    Vec3 local_boost{0.0f, 0.0f, 0.0f};
    for (u32 i = 0u; i < lights.count && i < kSceneMaxLocalLights; ++i) {
        const Vec4& ci = lights.color_intensity[i];
        local_boost += Vec3{ci.x, ci.y, ci.z} * ci.w;
    }
    return SceneHdUniforms{
        Vec4{env.ambient_color.x, env.ambient_color.y, env.ambient_color.z, env.hd_lighting ? 1.0f : 0.0f},
        Vec4{env.sun_color.x * env.sun_color.w + local_boost.x, env.sun_color.y * env.sun_color.w + local_boost.y,
             env.sun_color.z * env.sun_color.w + local_boost.z, brightmap_active ? kDefaultEmissiveGain : 0.0f},
        Vec4{0.0f, 0.0f, 0.0f, 0.0f},
    };
}

template <typename T> [[nodiscard]] u64 HashPod(u64 seed, const T& value) noexcept {
    constexpr u64 kPrime = 0x100000001b3ULL;
    const u64 h = core::Fnv1a64(std::as_bytes(std::span{&value, 1u}));
    return (seed ^ h) * kPrime;
}

template <typename T> [[nodiscard]] u64 HashSpanPod(u64 seed, Span<const T> values) noexcept {
    if (values.empty()) return seed;
    constexpr u64 kPrime = 0x100000001b3ULL;
    const u64 h = core::Fnv1a64(std::as_bytes(values));
    return (seed ^ h) * kPrime;
}

[[nodiscard]] bool HasMovingFx(const VisualFxSystem& fx, const WeatherParticlePool& pool) noexcept {
    return pool.ActiveCount() > 0u || fx.ActiveImpactPulseCount() > 0u;
}

[[nodiscard]] f32 ResolveTonemapOp(u8 env_tonemap, Hd2dTonemapMode post_mode) noexcept {
    constexpr f32 kTonemapLinear = 1.0f;
    constexpr f32 kTonemapAgx = 2.0f;
    constexpr f32 kTonemapAces = 3.0f;
    if (env_tonemap != 0u) return static_cast<f32>(env_tonemap);
    if (post_mode == Hd2dTonemapMode::Agx) return kTonemapAgx;
    if (post_mode == Hd2dTonemapMode::Aces) return kTonemapAces;
    return kTonemapLinear;
}

} // namespace

void Renderer::Impl::RetireHdrTargets() noexcept {
    for (TextureHandle* th : {&hdr_color, &bloom_a, &bloom_b}) {
        if (*th) {
            device.DestroyTexture(*th);
            *th = {};
        }
    }
    hdr_size = {};
    bloom_size = {};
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
    depth = device.CreateTexture({extent.x, extent.y, 1u, depth_format, "scene_depth", false, false});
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

bool Renderer::Impl::EnsureHdrTargets(UVec2 extent, bool need_bloom) {
    if (hdr_failed_extent == extent && hdr_failed_need_bloom == need_bloom) return false;
    auto fail_and_latch = [&]() noexcept {
        RetireHdrTargets();
        hdr_failed_extent = extent;
        hdr_failed_need_bloom = need_bloom;
        return false;
    };
    if (!black_tex) return fail_and_latch();
    if (!hdr_color || hdr_size != extent) {
        if (hdr_color) {
            device.DestroyTexture(hdr_color);
            hdr_color = {};
        }
        hdr_color = device.CreateTexture({extent.x, extent.y, 1u, hdr_format, "hdr_color", true, true});
        if (!device.Valid(hdr_color)) return fail_and_latch();
        hdr_size = extent;
    }
    if (!need_bloom) {
        for (TextureHandle* th : {&bloom_a, &bloom_b}) {
            if (*th) {
                device.DestroyTexture(*th);
                *th = {};
            }
        }
        bloom_size = {};
        hdr_failed_extent = {};
        return true;
    }
    const u32 divisor = ResolveBloomDownsampleDivisor(caps);
    const UVec2 bloom_extent{std::max(1u, extent.x / divisor), std::max(1u, extent.y / divisor)};
    if (!bloom_a || !bloom_b || bloom_size != bloom_extent) {
        for (TextureHandle* th : {&bloom_a, &bloom_b}) {
            if (*th) {
                device.DestroyTexture(*th);
                *th = {};
            }
        }
        bloom_a = device.CreateTexture({bloom_extent.x, bloom_extent.y, 1u, hdr_format, "bloom_a", true, true});
        bloom_b = device.CreateTexture({bloom_extent.x, bloom_extent.y, 1u, hdr_format, "bloom_b", true, true});
        if (!device.Valid(bloom_a) || !device.Valid(bloom_b)) return fail_and_latch();
        bloom_size = bloom_extent;
    }
    hdr_failed_extent = {};
    return true;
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
    const usize written = core::FillQuadIndices<u32>(indices, next_quads, 0u, core::QuadOrder::LoopCCW);
    if (written != index_count) return false;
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
        if (it == retained_bridge->retained_meshes.end()) return true;
        return UploadRetainedMesh(draw.mesh_handle, it->second);
    });
}

void Renderer::Impl::AppendRetainedMeshes(const sim::RenderFrameOutput& frame) {
    scene.retained_draws.clear();
    if (!has_world_cam || frame.retained_mesh_draws.empty()) return;
    if (scene.retained_draws.capacity() < frame.retained_mesh_draws.size()) {
        scene.retained_draws.reserve(frame.retained_mesh_draws.size());
    }
    for (const auto& draw : frame.retained_mesh_draws) {
        const auto it = retained_gpu_meshes.find(draw.mesh_handle);
        if (it == retained_gpu_meshes.end()) continue;
        const GpuRetainedMesh& gpu = it->second;
        const u32 count = gpu.has_indices ? gpu.index_count : gpu.vertex_count;
        if (count == 0u) continue;
        UVec2 tex_size{1u, 1u};
        const TextureHandle tex = LookupWorldTexture(world_textures, gpu.texture_id, &tex_size);
        const TextureHandle brightmap = LookupWorldTexture(world_textures, gpu.brightmap_id, nullptr);
        const Vec2 uv_scale = tex ? Vec2{static_cast<f32>(tex_size.x), static_cast<f32>(tex_size.y)} : Vec2{1.0f, 1.0f};
        const usize draw_idx = scene.retained_draws.size();
        scene.retained_draws.push_back(
            RetainedDrawItem{draw.mesh_handle, uv_scale, NormalizeModelTransform(draw.transform)});
        const bool flash = draw.flash || gpu.flash;
        Batch b{};
        b.layer = static_cast<i32>(draw.layer);
        b.image = tex;
        b.brightmap = brightmap;
        b.start = 0u;
        b.count = count;
        b.use_static_vb = true;
        b.indexed_quads = gpu.has_indices;
        b.blend = gpu.blend;
        b.depth_test = gpu.depth_test;
        b.depth_write = gpu.depth_write;
        b.solid_flash = flash;
        b.use_nearest_sampler = static_cast<bool>(tex);
        b.reorderable_opaque = IsReorderableOpaqueBatch(gpu.blend, gpu.depth_test, gpu.depth_write, flash, false);
        b.order = scene.next_batch_order++;
        b.retained_draw_idx = draw_idx;
        scene.batches.push_back(b);
    }
}

bool Renderer::Impl::PrepareUploads(const sim::RenderFrameOutput& frame, UVec2 size,
                                    const sim::HostBridge* retained_bridge) {
    // Hoist all lazy GPU uploads (present VB, 1x1 black fallback) strictly before the first render pass.
    if (!EnsurePresentVertexBuffer() || !EnsureBlackTexture()) return false;
    if (!SyncImages(frame.images) || !SyncWorldTextures(device, world_textures, frame.textures) ||
        !SyncRetainedMeshes(frame, retained_bridge) || !scene.Geometry(frame, images)) {
        return false;
    }
    has_world_cam = frame.camera.active;
    active_world_cam = has_world_cam ? BuildWorldCameraBasis(frame.camera, size) : WorldCameraBasis{};
    AppendRetainedMeshes(frame);
    AppendWorldGeometryWithBasis(scene, frame, active_world_cam, has_world_cam, world_textures);
    visual_fx.SetViewportSize(static_cast<f32>(size.x), static_cast<f32>(size.y));
    scene.AppendFxGeometry(visual_fx, weather_particles, size);
    if (!BuildSceneCaptions(scene, atlas, frame.labels, size)) return false;
    if (scene.Empty()) return true;
    if (!atlas.Upload(device)) return false;
    SortSceneBatches(scene);
    MergeAdjacentCompatibleBatches(scene);
    if (NeedsStaticUpload(scene)) {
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

bool Renderer::Impl::Prepare(CommandListHandle cmd, const sim::RenderFrameOutput& frame, UVec2 size,
                             const sim::HostBridge* retained_bridge) {
    // Record all uploads into the caller's command buffer strictly before the first render pass.
    device.BeginUploadBatch(cmd);
    const bool ok = PrepareUploads(frame, size, retained_bridge);
    const bool flushed = device.EndUploadBatch(cmd);
    return ok && flushed;
}

PipelineHandle Renderer::Impl::PipelineFor(const PipelineQuery& query) {
    const BlendState rhi_blend = ToRhiBlend(query.blend);
    if (query.depthless_ui) {
        const usize ui_idx = UiPipelineIndex(rhi_blend, query.solid_flash);
        return query.alpha_mask ? ui_mask_pipelines[ui_idx] : ui_pipelines[ui_idx];
    }
    const usize idx = PipelineIndex(rhi_blend, query.depth_test, query.depth_write, query.solid_flash);
    if (!query.alpha_mask) {
        return query.hdr ? hd_pipelines[idx] : pipelines[idx];
    }
    auto& table = query.hdr ? hd_mask_pipelines : mask_pipelines;
    if (table[idx]) return table[idx];
    const PipelineHandle pso =
        CreateMaskPipeline(device, mask_shaders,
                           PipelineCreateDesc{.color_format = query.hdr ? hdr_format : swapchain_format,
                                              .depth_format = depth_format,
                                              .blend_state = rhi_blend,
                                              .depth_test = query.depth_test,
                                              .depth_write = query.depth_write,
                                              .alpha_mask = true,
                                              .hdr = query.hdr});
    if (!device.Valid(pso)) return {};
    table[idx] = pso;
    return pso;
}

PipelineHandle Renderer::Impl::EnsureWorldPipeline(const PipelineQuery& query) {
    const BlendState rhi_blend = ToRhiBlend(query.blend);
    const auto idx = PipelineIndex(rhi_blend, query.depth_test, query.depth_write, query.solid_flash);
    auto& table = query.hdr ? world_hd_pipelines : world_pipelines;
    if (table[idx]) return table[idx];
    const PipelineHandle pso =
        CreateWorldPipeline(device, world_shaders,
                            PipelineCreateDesc{.color_format = query.hdr ? hdr_format : swapchain_format,
                                               .depth_format = depth_format,
                                               .blend_state = rhi_blend,
                                               .depth_test = query.depth_test,
                                               .depth_write = query.depth_write,
                                               .solid_flash = query.solid_flash,
                                               .hdr = query.hdr});
    if (!device.Valid(pso)) return {};
    table[idx] = pso;
    return pso;
}

bool Renderer::Impl::IssueRetainedDraw(CommandListHandle cmd, const Batch& batch, BufferHandle& bound_index_buffer) {
    const RetainedDrawItem& item = scene.retained_draws[batch.retained_draw_idx];
    const auto it = retained_gpu_meshes.find(item.mesh_handle);
    if (it == retained_gpu_meshes.end()) return false;
    const GpuRetainedMesh& gpu = it->second;
    const WorldCameraUniform cam_u = BuildWorldCameraUniform(active_world_cam, item.uv_scale, item.model);
    if (!device.CmdPushVertexUniform(cmd, 0u, std::as_bytes(std::span{&cam_u, 1u}))) return false;
    device.CmdBindVertexBuffer(cmd, gpu.vb, 0u, 0u);
    if (gpu.has_indices) {
        if (bound_index_buffer != gpu.ib) {
            if (!device.CmdBindIndexBuffer(cmd, gpu.ib, IndexFormat::Uint32, 0u)) return false;
            bound_index_buffer = gpu.ib;
        }
        return device.CmdDrawIndexed(cmd, gpu.index_count, 1u, 0u, 0);
    }
    device.CmdDraw(cmd, gpu.vertex_count);
    return true;
}

bool Renderer::Impl::IssueBatchDraw(CommandListHandle cmd, const Batch& batch, BufferHandle& bound_index_buffer) {
    if (batch.retained_draw_idx != kInvalidRetainedDraw) {
        return IssueRetainedDraw(cmd, batch, bound_index_buffer);
    }
    if (batch.indexed_quads) {
        const usize quad_count = batch.count / core::kQuadVertexCount;
        const usize index_count = quad_count * core::kQuadTriangleIndexCount;
        if (index_count == 0u || index_count > kMaxBufferBytes) return false;
        device.CmdBindVertexBuffer(cmd, quad_buffer, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
        if (bound_index_buffer != quad_index_buffer) {
            if (!device.CmdBindIndexBuffer(cmd, quad_index_buffer, IndexFormat::Uint32, 0u)) return false;
            bound_index_buffer = quad_index_buffer;
        }
        return device.CmdDrawIndexed(cmd, static_cast<u32>(index_count), 1u, 0u, 0);
    }
    const BufferHandle vb = batch.use_static_vb ? static_buffer : buffer;
    device.CmdBindVertexBuffer(cmd, vb, 0u, static_cast<u32>(batch.start * sizeof(Vertex)));
    device.CmdDraw(cmd, static_cast<u32>(batch.count));
    return true;
}

bool Renderer::Impl::DrawBatch(CommandListHandle cmd, const Batch& batch, const DrawBatchArgs& args,
                               DrawBatchState& state) {
    const bool is_retained = batch.retained_draw_idx != kInvalidRetainedDraw;
    const PipelineQuery pquery{
        .blend = batch.blend,
        .depth_test = batch.depth_test,
        .depth_write = batch.depth_write,
        .solid_flash = batch.solid_flash,
        .hdr = args.hdr,
        .alpha_mask = !batch.image && atlas.IsR8Mask(),
        .depthless_ui = args.depthless_ui,
    };
    PipelineHandle desired{};
    if (batch.present_image) {
        desired = args.depthless_ui ? present_target_pipeline : present_pipeline;
    } else if (is_retained) {
        desired = EnsureWorldPipeline(pquery);
    } else {
        desired = PipelineFor(pquery);
    }
    if (!desired) return false;
    if (desired != state.bound_pipeline) {
        device.CmdBindPipeline(cmd, desired);
        state.bound_pipeline = desired;
    }
    if (batch.present_image) {
        device.CmdSetViewport(cmd, ComputePresentViewport(batch.viewport_rect, args.present_dst));
        state.custom_viewport = true;
    } else if (state.custom_viewport) {
        device.CmdSetViewport(cmd, args.full_viewport);
        state.custom_viewport = false;
    }
    if (batch.has_scissor) {
        if (!device.CmdSetScissor(cmd, batch.scissor)) return false;
        state.custom_scissor = true;
    } else if (state.custom_scissor) {
        if (!device.CmdSetScissor(cmd, args.full_scissor)) return false;
        state.custom_scissor = false;
    }
    const auto texture = batch.image ? batch.image : atlas.texture.handle;
    const auto sampler = batch.use_nearest_sampler ? nearest : linear;
    if (!device.CmdBindFragmentSampler(cmd, texture, sampler, 0u)) return false;
    if (args.hdr) {
        const bool has_brightmap = static_cast<bool>(batch.brightmap);
        if (has_brightmap != state.bound_brightmap_active) {
            const SceneHdUniforms scene_u = MakeSceneHdUniforms(active_env, scene.local_lights, has_brightmap);
            if (!device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&scene_u, 1u}))) return false;
            state.bound_brightmap_active = has_brightmap;
        }
        const auto bm = has_brightmap ? batch.brightmap : black_tex;
        if (!device.CmdBindFragmentSampler(cmd, bm, nearest, 1u)) return false;
    }
    return IssueBatchDraw(cmd, batch, state.bound_index_buffer);
}

bool Renderer::Impl::RenderBatchRange(CommandListHandle cmd, const BatchRangeDesc& desc) {
    DrawBatchState state{};
    const DrawBatchArgs args{
        .present_dst = desc.present_dst,
        .full_viewport =
            Viewport{0.0f, 0.0f, static_cast<f32>(desc.extent.x), static_cast<f32>(desc.extent.y), 0.0f, 1.0f},
        .full_scissor = ScissorRect{0, 0, desc.extent.x, desc.extent.y},
        .hdr = desc.hdr,
        .depthless_ui = desc.depthless_ui,
    };
    for (const auto& batch : scene.batches) {
        if (batch.count == 0u) continue;
        if (desc.only_world && batch.layer >= kUiOverlayMinLayer) continue;
        if (desc.only_ui && batch.layer < kUiOverlayMinLayer) continue;
        if (!DrawBatch(cmd, batch, args, state)) return false;
    }
    return true;
}

bool Renderer::Impl::RenderBloomPasses(CommandListHandle cmd) {
    constexpr f32 kBloomKnee = 0.5f;
    constexpr u32 kFullScreenVerts = 3u;
    const BloomExtractUniforms ext_u{Vec4{std::exp2(post_config.bloom.threshold_ev), kBloomKnee,
                                          1.0f / static_cast<f32>(bloom_size.x),
                                          1.0f / static_cast<f32>(bloom_size.y)}};
    const std::array<ColorAttachmentDesc, 1> ext_attach{{
        ColorAttachmentDesc{bloom_a, LoadOp::DontCare, StoreOp::Store, Vec4{0.0f}, true},
    }};
    RenderPassDesc ext_pass{};
    ext_pass.debug_name = "hd2d_bloom_extract";
    ext_pass.color_attachments = ext_attach;
    device.CmdBeginPass(cmd, ext_pass);
    device.CmdBindPipeline(cmd, bloom_extract_pso);
    bool ok = device.CmdBindFragmentSampler(cmd, hdr_color, linear, 0u) &&
              device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&ext_u, 1u}));
    if (ok) device.CmdDraw(cmd, kFullScreenVerts);
    device.CmdEndPass(cmd);
    if (!ok) return false;

    const BloomBlurUniforms blur_h{Vec4{1.0f / static_cast<f32>(bloom_size.x), 0.0f, post_config.bloom.scatter, 0.0f}};
    const std::array<ColorAttachmentDesc, 1> bh_attach{{
        ColorAttachmentDesc{bloom_b, LoadOp::DontCare, StoreOp::Store, Vec4{0.0f}, true},
    }};
    RenderPassDesc bh_pass{};
    bh_pass.debug_name = "hd2d_bloom_blur_h";
    bh_pass.color_attachments = bh_attach;
    device.CmdBeginPass(cmd, bh_pass);
    device.CmdBindPipeline(cmd, bloom_blur_pso);
    ok = device.CmdBindFragmentSampler(cmd, bloom_a, linear, 0u) &&
         device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&blur_h, 1u}));
    if (ok) device.CmdDraw(cmd, kFullScreenVerts);
    device.CmdEndPass(cmd);
    if (!ok) return false;

    const BloomBlurUniforms blur_v{Vec4{0.0f, 1.0f / static_cast<f32>(bloom_size.y), post_config.bloom.scatter, 0.0f}};
    const std::array<ColorAttachmentDesc, 1> bv_attach{{
        ColorAttachmentDesc{bloom_a, LoadOp::DontCare, StoreOp::Store, Vec4{0.0f}, true},
    }};
    RenderPassDesc bv_pass{};
    bv_pass.debug_name = "hd2d_bloom_blur_v";
    bv_pass.color_attachments = bv_attach;
    device.CmdBeginPass(cmd, bv_pass);
    device.CmdBindPipeline(cmd, bloom_blur_pso);
    ok = device.CmdBindFragmentSampler(cmd, bloom_b, linear, 0u) &&
         device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&blur_v, 1u}));
    if (ok) device.CmdDraw(cmd, kFullScreenVerts);
    device.CmdEndPass(cmd);
    return ok;
}

bool Renderer::Impl::RenderCompositePass(CommandListHandle cmd, TextureHandle target, bool use_bloom) {
    constexpr u32 kFullScreenVerts = 3u;
    const f32 encode_srgb = NeedsShaderSrgbEncode(swapchain_format) ? 1.0f : 0.0f;
    const Hd2dCompositeUniforms comp_u{
        Vec4{std::exp2(post_config.tonemap.exposure_ev), post_config.tonemap.contrast, post_config.tonemap.saturation,
             ResolveTonemapOp(active_env.tonemap, post_config.tonemap.mode)},
        Vec4{use_bloom ? post_config.bloom.intensity : 0.0f,
             post_config.vignette.enabled ? post_config.vignette.intensity : 0.0f, post_config.vignette.roundness,
             post_config.vignette.smoothness},
        Vec4{0.0f, 0.0f, 0.0f, 0.0f},
        Vec4{encode_srgb, 0.0f, 0.0f, 0.0f},
    };
    const std::array<ColorAttachmentDesc, 1> out_attach{{
        ColorAttachmentDesc{target, LoadOp::DontCare, StoreOp::Store, Vec4{0.0f}, false},
    }};
    RenderPassDesc pass{};
    pass.debug_name = "hd2d_composite";
    pass.color_attachments = out_attach;
    device.CmdBeginPass(cmd, pass);
    device.CmdBindPipeline(cmd, composite_pso);
    const bool ok = device.CmdBindFragmentSampler(cmd, hdr_color, linear, 0u) &&
                    device.CmdBindFragmentSampler(cmd, use_bloom ? bloom_a : black_tex, linear, 1u) &&
                    device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&comp_u, 1u}));
    if (ok) device.CmdDraw(cmd, kFullScreenVerts);
    device.CmdEndPass(cmd);
    return ok;
}

bool Renderer::Impl::RenderLdrScenePass(CommandListHandle cmd, TextureHandle target, UVec2 extent, DisplayRectPx rect,
                                        Vec4 clear) {
    const std::array<ColorAttachmentDesc, 1> color_attach{{
        ColorAttachmentDesc{target, LoadOp::Clear, StoreOp::Store, clear, false},
    }};
    RenderPassDesc pass{};
    pass.debug_name = "scene";
    pass.color_attachments = color_attach;
    pass.depth_attachment = DepthAttachmentDesc{depth, LoadOp::Clear, StoreOp::DontCare, 1.0f, true};
    device.CmdBeginPass(cmd, pass);
    const bool ok = RenderBatchRange(cmd, BatchRangeDesc{.extent = extent, .present_dst = rect});
    device.CmdEndPass(cmd);
    return ok;
}

bool Renderer::Impl::RenderWorldHdToTarget(CommandListHandle cmd, TextureHandle target, UVec2 extent, Vec4 clear,
                                           bool use_bloom) {
    const SceneHdUniforms scene_u = MakeSceneHdUniforms(active_env, scene.local_lights, false);
    const DisplayRectPx full_rect{0, 0, static_cast<i32>(extent.x), static_cast<i32>(extent.y)};
    const std::array<ColorAttachmentDesc, 1> hdr_attach{{
        ColorAttachmentDesc{hdr_color, LoadOp::Clear, StoreOp::Store, clear, true},
    }};
    RenderPassDesc hdr_pass{};
    hdr_pass.debug_name = "scene_hdr";
    hdr_pass.color_attachments = hdr_attach;
    hdr_pass.depth_attachment = DepthAttachmentDesc{depth, LoadOp::Clear, StoreOp::DontCare, 1.0f, true};
    device.CmdBeginPass(cmd, hdr_pass);
    const bool ok =
        device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&scene_u, 1u})) &&
        RenderBatchRange(cmd,
                         BatchRangeDesc{.extent = extent, .present_dst = full_rect, .hdr = true, .only_world = true});
    device.CmdEndPass(cmd);
    if (!ok || (use_bloom && !RenderBloomPasses(cmd))) return false;
    return RenderCompositePass(cmd, target, use_bloom);
}

bool Renderer::Impl::RenderUiOverlayPass(CommandListHandle cmd, TextureHandle target, UVec2 extent,
                                         DisplayRectPx present_dst, Vec4 clear) {
    const bool has_ui_overlay = std::ranges::any_of(
        scene.batches, [](const Batch& batch) { return batch.count > 0u && batch.layer >= kUiOverlayMinLayer; });
    if (!has_ui_overlay) return true;
    const std::array<ColorAttachmentDesc, 1> ui_attach{{
        ColorAttachmentDesc{target, LoadOp::Load, StoreOp::Store, clear, false},
    }};
    RenderPassDesc ui_pass{};
    ui_pass.debug_name = "ui_overlay";
    ui_pass.color_attachments = ui_attach;
    device.CmdBeginPass(cmd, ui_pass);
    const bool ok = RenderBatchRange(
        cmd, BatchRangeDesc{.extent = extent, .present_dst = present_dst, .only_ui = true, .depthless_ui = true});
    device.CmdEndPass(cmd);
    return ok;
}

u64 Renderer::Impl::ComputeWorldSceneCacheKey(UVec2 rt_extent, Vec4 clear, bool run_hdr,
                                              bool use_bloom) const noexcept {
    u64 key = core::kFnv1a64OffsetBasis;
    key = HashPod(key, rt_extent);
    key = HashPod(key, swapchain_format);
    key = HashPod(key, shader_reload_count);
    key = HashPod(key, fx_epoch);
    key = HashPod(key, run_hdr);
    key = HashPod(key, use_bloom);
    key = HashPod(key, clear);
    key = HashPod(key, active_env);
    key = HashPod(key, post_config);
    key = HashPod(key, has_world_cam);
    if (has_world_cam) key = HashPod(key, active_world_cam);
    key = HashPod(key, scene.local_lights);
    key = HashSpanPod(key, visual_fx.ShadowCasters());
    for (const Batch& b : scene.batches) {
        if (b.count == 0u || b.layer >= kUiOverlayMinLayer) continue;
        key = HashPod(key, b.layer);
        key = HashPod(key, b.image.Packed());
        key = HashPod(key, b.brightmap.Packed());
        key = HashPod(key, b.start);
        key = HashPod(key, b.count);
        key = HashPod(key, b.blend);
        key = HashPod(key, b.use_static_vb);
        key = HashPod(key, b.indexed_quads);
        if (b.retained_draw_idx != kInvalidRetainedDraw && b.retained_draw_idx < scene.retained_draws.size()) {
            key = HashPod(key, scene.retained_draws[b.retained_draw_idx]);
        } else if (b.use_static_vb && b.start + b.count <= scene.static_vertices.size()) {
            key = HashSpanPod(key, Span<const Vertex>{scene.static_vertices.data() + b.start, b.count});
        } else if (b.indexed_quads && b.start + b.count <= scene.quad_vertices.size()) {
            key = HashSpanPod(key, Span<const Vertex>{scene.quad_vertices.data() + b.start, b.count});
        } else if (b.start + b.count <= scene.vertices.size()) {
            key = HashSpanPod(key, Span<const Vertex>{scene.vertices.data() + b.start, b.count});
        }
    }
    return key;
}

bool Renderer::Impl::RenderPresentScalePass(CommandListHandle cmd, TextureHandle target, const ViewportPlan& plan) {
    if (!present_vb) return false;
    const Vec4 border_clear{0.0f, 0.0f, 0.0f, 1.0f};
    const std::array<ColorAttachmentDesc, 1> present_attach{{
        ColorAttachmentDesc{target, LoadOp::Clear, StoreOp::Store, border_clear, false},
    }};
    RenderPassDesc pass{};
    pass.debug_name = "present_scale";
    pass.color_attachments = present_attach;
    device.CmdBeginPass(cmd, pass);
    const Viewport vp{static_cast<f32>(plan.present_rect.x),
                      static_cast<f32>(plan.present_rect.y),
                      static_cast<f32>(std::max(1, plan.present_rect.w)),
                      static_cast<f32>(std::max(1, plan.present_rect.h)),
                      0.0f,
                      1.0f};
    device.CmdSetViewport(cmd, vp);
    device.CmdBindPipeline(cmd, present_target_pipeline);
    const bool ok = device.CmdBindFragmentSampler(cmd, scene_color, linear, 0u);
    if (ok) {
        device.CmdBindVertexBuffer(cmd, present_vb, 0u, 0u);
        device.CmdDraw(cmd, static_cast<u32>(core::kFullscreenTriangleVertexCount));
    }
    device.CmdEndPass(cmd);
    return ok;
}

bool Renderer::Impl::RenderHdrCached(CommandListHandle cmd, TextureHandle target, UVec2 extent,
                                     const ViewportPlan& plan, Vec4 clear) {
    const UVec2 rt_extent = plan.uses_offscreen_target ? plan.render_extent : extent;
    const bool use_bloom = post_config.bloom.enabled && device.Valid(bloom_extract_pso) && device.Valid(bloom_blur_pso);
    if (!EnsureSceneColor(rt_extent) || !EnsureDepth(rt_extent)) {
        RetireOffscreenTargets();
        (void)device.Submit(cmd);
        return false;
    }
    const u64 cache_key = ComputeWorldSceneCacheKey(rt_extent, clear, true, use_bloom);
    const bool moving_fx = HasMovingFx(visual_fx, weather_particles);
    const bool can_reuse = scene_color_cache_valid && scene_color_cache_hdr && scene_color_cache_bloom == use_bloom &&
                           scene_color_cache_key == cache_key && !moving_fx;
    bool ok = true;
    if (can_reuse) {
        ++scene_color_cache_hits;
    } else {
        ok = RenderWorldHdToTarget(cmd, scene_color, rt_extent, clear, use_bloom);
        scene_color_cache_valid = ok && !moving_fx;
        scene_color_cache_hdr = true;
        scene_color_cache_bloom = use_bloom;
        scene_color_cache_key = cache_key;
        ++scene_color_cache_misses;
    }
    if (ok) ok = RenderPresentScalePass(cmd, target, plan);
    if (ok) ok = RenderUiOverlayPass(cmd, target, extent, plan.present_rect, clear);
    const auto stats = device.Submit(cmd);
    return ok && stats.pass_count > 0u;
}

bool Renderer::Impl::Render(CommandListHandle cmd, TextureHandle target, UVec2 extent, const ViewportPlan& plan,
                            Vec4 clear) {
    const bool single_present_image = (scene.batches.size() == 1u && scene.batches.front().present_image);
    const bool use_bloom = post_config.bloom.enabled && device.Valid(bloom_extract_pso) && device.Valid(bloom_blur_pso);
    const UVec2 rt_extent = plan.uses_offscreen_target ? plan.render_extent : extent;
    const bool run_hdr =
        hd_post_active && !scene.Empty() && !single_present_image && EnsureHdrTargets(rt_extent, use_bloom);
    if (run_hdr) {
        return RenderHdrCached(cmd, target, extent, plan, clear);
    }

    const bool direct_fast_path =
        single_present_image || (!plan.uses_offscreen_target && filter == PresentationFilter::Nearest);
    if (direct_fast_path) {
        if (!EnsureDepth(extent)) {
            RetireOffscreenTargets();
            (void)device.Submit(cmd);
            return false;
        }
        const bool ok = RenderLdrScenePass(cmd, target, extent, plan.present_rect, clear);
        const auto stats = device.Submit(cmd);
        return ok && stats.pass_count > 0u && (scene.Empty() || stats.draw_calls > 0u);
    }

    if (!EnsureSceneColor(rt_extent) || !EnsureDepth(rt_extent)) {
        RetireOffscreenTargets();
        (void)device.Submit(cmd);
        return false;
    }
    const DisplayRectPx rt_rect{0, 0, static_cast<i32>(rt_extent.x), static_cast<i32>(rt_extent.y)};
    bool ok = RenderLdrScenePass(cmd, scene_color, rt_extent, rt_rect, clear);
    InvalidateSceneColorCache();
    if (ok) ok = RenderPresentScalePass(cmd, target, plan);
    const auto stats = device.Submit(cmd);
    return ok && stats.pass_count > 0u;
}

} // namespace client
