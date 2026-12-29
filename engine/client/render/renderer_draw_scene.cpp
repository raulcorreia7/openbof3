#include <engine/core/hash.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace client {

using namespace rhi;
using namespace internal;

namespace {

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
    for (usize i = 0u; i < labels.size(); ++i) {
        if (!scene.Label(atlas, labels[i], size, scene.captions[i])) return false;
    }
    return true;
}

[[nodiscard]] bool NeedsStaticUpload(const Scene& scene) noexcept {
    return !scene.static_vertices.empty() && scene.static_vb_dirty;
}

[[nodiscard]] bool IsActorSpriteBatch(const Batch& batch) noexcept {
    constexpr i32 kActorSpriteMinLayer = 2;
    return !batch.present_image && !batch.use_static_vb && !batch.indexed_quads &&
           batch.retained_draw_idx == kInvalidRetainedDraw && batch.layer >= kActorSpriteMinLayer &&
           batch.layer < kUiOverlayMinLayer && batch.blend == sim::BlendMode::Alpha && !batch.brightmap;
}

constexpr u8 kDrawMetaRenderClassActor = 3u;
constexpr u8 kDrawMetaFlagNoBloomBit = 1u;
constexpr u8 kDrawMetaFlagGroundedBit = 2u;

[[nodiscard]] u64 HashDrawMeta(Span<const contract::DrawMeta> items) noexcept {
    u64 h = core::kFnv1a64OffsetBasis;
    constexpr u64 kPrime = 0x100000001B3ULL;
    for (const auto& m : items) {
        h = (h ^ m.draw_id) * kPrime;
        h = (h ^ static_cast<u64>(m.render_class)) * kPrime;
        h = (h ^ static_cast<u64>(m.flags)) * kPrime;
        const u32 sy = std::bit_cast<u32>(m.support_y);
        h = (h ^ static_cast<u64>(sy)) * kPrime;
    }
    return h;
}

[[nodiscard]] u8 ClassifyDrawMetaActorMode(const contract::DrawMeta& meta) noexcept {
    if (meta.render_class != kDrawMetaRenderClassActor) return 0u;
    const bool grounded = (meta.flags & kDrawMetaFlagGroundedBit) != 0u || (meta.flags & kDrawMetaFlagNoBloomBit) == 0u;
    return grounded ? 1u : 2u;
}

} // namespace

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
        scene.retained_draws.push_back(RetainedDrawItem{
            .mesh_handle = draw.mesh_handle,
            .vb = gpu.vb,
            .ib = gpu.ib,
            .vertex_count = gpu.vertex_count,
            .index_count = gpu.index_count,
            .uv_scale = uv_scale,
            .model = NormalizeModelTransform(draw.transform),
            .has_indices = gpu.has_indices,
        });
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
    if (!EnsurePresentVertexBuffer() || !EnsureBlackTexture()) return false;
    scene.flash_reduction = post_config.flash_reduction;
    scene.attenuate_ui_flashes = post_config.modern_lighting;
    if (!SyncImages(frame.images) || !SyncWorldTextures(device, world_textures, frame.textures) ||
        !SyncRetainedMeshes(frame, retained_bridge) || !scene.Geometry(frame, images)) {
        return false;
    }
    has_world_cam = frame.camera.active;
    active_world_cam = has_world_cam ? BuildWorldCameraBasis(frame.camera, size) : WorldCameraBasis{};
    visual_fx.SetViewportSize(static_cast<f32>(size.x), static_cast<f32>(size.y));
    world_lighting =
        BuildWorldLightingState(active_env, post_config, visual_fx, weather_particles, size, anim_time_sec);
    batch_actor_meta.clear();
    has_draw_meta = !frame.draw_meta.empty();
    draw_meta_hash = has_draw_meta ? HashDrawMeta(frame.draw_meta) : 0u;
    const usize retained_batch_start = scene.batches.size();
    AppendRetainedMeshes(frame);
    const usize world_batch_start = scene.batches.size();
    AppendWorldGeometryWithBasis(scene, frame, active_world_cam, has_world_cam, world_textures, &world_lighting);
    if (has_draw_meta) {
        ankerl::unordered_dense::map<u64, u8> meta_by_id{};
        meta_by_id.reserve(frame.draw_meta.size());
        u8 fallback_actor_mode = 0u;
        for (const auto& m : frame.draw_meta) {
            const u8 mode = ClassifyDrawMetaActorMode(m);
            meta_by_id[m.draw_id] = mode;
            if (mode != 0u && fallback_actor_mode == 0u) fallback_actor_mode = mode;
        }
        for (usize i = retained_batch_start; i < world_batch_start; ++i) {
            const Batch& b = scene.batches[i];
            if (b.retained_draw_idx < scene.retained_draws.size()) {
                const u64 mesh_id = scene.retained_draws[b.retained_draw_idx].mesh_handle;
                if (const auto it = meta_by_id.find(mesh_id); it != meta_by_id.end()) {
                    batch_actor_meta[b.order] = it->second;
                }
            }
        }
        usize sprite_idx = 0u;
        for (usize i = world_batch_start; i < scene.batches.size(); ++i) {
            const Batch& b = scene.batches[i];
            if (!IsActorSpriteBatch(b)) continue;
            if (const auto it = meta_by_id.find(static_cast<u64>(sprite_idx)); it != meta_by_id.end()) {
                batch_actor_meta[b.order] = it->second;
            } else if (sprite_idx < frame.world_sprites.size()) {
                const u64 tex_id = frame.world_sprites[sprite_idx].texture_id;
                if (const auto tit = meta_by_id.find(tex_id); tit != meta_by_id.end()) {
                    batch_actor_meta[b.order] = tit->second;
                } else if (fallback_actor_mode != 0u) {
                    batch_actor_meta[b.order] = fallback_actor_mode;
                }
            }
            ++sprite_idx;
        }
    }
    scene.AppendFxGeometry(visual_fx, weather_particles, size, &world_lighting);
    if (!BuildSceneCaptions(scene, atlas, frame.labels, size)) return false;
    if (scene.Empty()) return true;
    if (!atlas.Upload(device)) return false;
    SortSceneBatches(scene);
    MergeAdjacentCompatibleBatches(scene);
    if (NeedsStaticUpload(scene)) {
        if (!UploadVertexBuffer(static_buffer, static_capacity, scene.static_vertices, "scene_static")) return false;
        scene.static_vb_dirty = false;
    }
    if (!scene.vertices.empty() && !UploadVertexBuffer(buffer, capacity, scene.vertices, "scene")) return false;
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
    if (!query.alpha_mask) return query.hdr ? hd_pipelines[idx] : pipelines[idx];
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
    const usize idx = PipelineIndex(rhi_blend, query.depth_test, query.depth_write, query.solid_flash);
    const bool precise = post_config.precise_geometry && !world_precise_shaders.vertex.empty();
    auto& hd_table = precise ? world_hd_precise_pipelines : world_hd_pipelines;
    auto& ldr_table = precise ? world_precise_pipelines : world_pipelines;
    auto& table = query.hdr ? hd_table : ldr_table;
    if (table[idx]) return table[idx];
    const auto& blobs = precise ? world_precise_shaders : world_shaders;
    const PipelineHandle pso =
        CreateWorldPipeline(device, blobs,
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
    if (!item.vb) return false;
    const WorldCameraUniform cam_u = BuildWorldCameraUniform(active_world_cam, item.uv_scale, item.model);
    if (!device.CmdPushVertexUniform(cmd, 0u, std::as_bytes(std::span{&cam_u, 1u}))) return false;
    device.CmdBindVertexBuffer(cmd, item.vb, 0u, 0u);
    if (item.has_indices) {
        if (bound_index_buffer != item.ib) {
            if (!device.CmdBindIndexBuffer(cmd, item.ib, IndexFormat::Uint32, 0u)) return false;
            bound_index_buffer = item.ib;
        }
        return device.CmdDrawIndexed(cmd, item.index_count, 1u, 0u, 0);
    }
    device.CmdDraw(cmd, item.vertex_count);
    return true;
}

bool Renderer::Impl::IssueBatchDraw(CommandListHandle cmd, const Batch& batch, BufferHandle& bound_index_buffer) {
    if (batch.retained_draw_idx != kInvalidRetainedDraw) return IssueRetainedDraw(cmd, batch, bound_index_buffer);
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
    device.CmdBindVertexBuffer(cmd, batch.use_static_vb ? static_buffer : buffer, 0u,
                               static_cast<u32>(batch.start * sizeof(Vertex)));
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
        u8 actor_mode = 0u;
        if (has_draw_meta) {
            if (const auto it = batch_actor_meta.find(batch.order); it != batch_actor_meta.end()) {
                actor_mode = it->second;
            } else if (IsActorSpriteBatch(batch)) {
                actor_mode = 1u;
            }
        } else if (IsActorSpriteBatch(batch)) {
            actor_mode = 1u;
        }
        if (has_brightmap != state.bound_brightmap_active || actor_mode != state.bound_actor_mode) {
            UnifiedSceneHdUniforms scene_u = BuildUnifiedSceneHdUniforms(world_lighting, has_brightmap);
            scene_u.viewport_inv.w = static_cast<f32>(actor_mode);
            if (!device.CmdPushFragmentUniform(cmd, 0u, std::as_bytes(std::span{&scene_u, 1u}))) return false;
            state.bound_brightmap_active = has_brightmap;
            state.bound_actor_mode = actor_mode;
        }
        if (!device.CmdBindFragmentSampler(cmd, has_brightmap ? batch.brightmap : black_tex, nearest, 1u)) return false;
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
    const UnifiedSceneHdUniforms scene_u = BuildUnifiedSceneHdUniforms(world_lighting, false);
    const DisplayRectPx full_rect{0, 0, static_cast<i32>(extent.x), static_cast<i32>(extent.y)};
    const std::array<ColorAttachmentDesc, 2> hdr_attach{{
        ColorAttachmentDesc{hdr_color, LoadOp::Clear, StoreOp::Store, clear, true},
        ColorAttachmentDesc{scene_receiver, LoadOp::Clear, StoreOp::Store, Vec4{0.0f, 0.0f, 0.0f, 0.0f}, true},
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
    if (!ok) return false;
    const bool use_rc = post_config.radiance_cascades != LightingQuality::Off && caps.supports_compute &&
                        device.Valid(rc_compute_pso) && device.Valid(rc_c0) && device.Valid(rc_c1) &&
                        rc_grid_size.x > 0u && rc_grid_size.y > 0u;
    const bool use_lighting_pass =
        (use_rc || post_config.ambient_occlusion != LightingQuality::Off || post_config.modern_shadows ||
         post_config.soft_shadows != LightingQuality::Off || post_config.contact_shadows != EffectIntensity::Off) &&
        device.Valid(ao_shadow_pso) && device.Valid(hdr_lit);
    if (use_lighting_pass) {
        if (use_rc && !RenderRadianceCascadesPass(cmd, extent)) return false;
        if (!RenderLightingAoShadowPass(cmd, extent, use_rc)) return false;
    }
    const TextureHandle lit_source = use_lighting_pass ? hdr_lit : hdr_color;
    if (use_bloom && !RenderBloomPasses(cmd, lit_source)) return false;
    return RenderCompositePass(cmd, target, lit_source, use_bloom);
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

} // namespace client
