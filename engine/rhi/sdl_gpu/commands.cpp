// SDL_GPU command list lifecycle, render passes, barriers, viewport/scissor, and submission.
#include <engine/core/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <array>
#include <bit>
#include <utility>

namespace rhi {

using namespace internal;
using internal::FnvMixU64;

namespace {

constexpr u64 kScissorHashTag = 0x5C15u;

[[nodiscard]] SDL_GPULoadOp ToSdlLoadOp(LoadOp op) noexcept {
    switch (op) {
    case LoadOp::Load:
        return SDL_GPU_LOADOP_LOAD;
    case LoadOp::Clear:
        return SDL_GPU_LOADOP_CLEAR;
    case LoadOp::DontCare:
        return SDL_GPU_LOADOP_DONT_CARE;
    }
    return SDL_GPU_LOADOP_LOAD;
}

[[nodiscard]] SDL_GPUStoreOp ToSdlStoreOp(StoreOp op) noexcept {
    switch (op) {
    case StoreOp::Store:
        return SDL_GPU_STOREOP_STORE;
    case StoreOp::DontCare:
        return SDL_GPU_STOREOP_DONT_CARE;
    }
    return SDL_GPU_STOREOP_STORE;
}

bool FillColorAttachmentInfo(internal::ResourcePool<TextureRecord>& textures, const ColorAttachmentDesc& attach,
                             SDL_GPUColorTargetInfo& out, TextureFormat& out_format) noexcept {
    auto* rec = textures.get(
        internal::ResourcePool<TextureRecord>::HandleType{attach.texture.index, attach.texture.generation});
    if (rec == nullptr || rec->gpu_tex == nullptr || !rec->desc.render_target ||
        IsDepthTextureFormat(rec->desc.format)) {
        return false;
    }
    out = SDL_GPUColorTargetInfo{};
    out.texture = rec->gpu_tex;
    out.clear_color =
        SDL_FColor{attach.clear_value.x, attach.clear_value.y, attach.clear_value.z, attach.clear_value.w};
    out.load_op = ToSdlLoadOp(attach.load_op);
    out.store_op = ToSdlStoreOp(attach.store_op);
    out.cycle = ResolveAttachmentCycle(attach.cycle, attach.load_op, rec->is_swapchain);
    out_format = rec->desc.format;
    return true;
}

bool BuildColorTargets(internal::ResourcePool<TextureRecord>& textures, const RenderPassDesc& desc,
                       std::array<SDL_GPUColorTargetInfo, kMaxColorTargets>& out,
                       std::array<TextureFormat, kMaxColorTargets>& out_formats, u32& out_count) noexcept {
    out_count = 0u;
    if (!desc.color_attachments.empty()) {
        if (desc.color_attachments.size() > out.size()) return false;
        for (const ColorAttachmentDesc& attach : desc.color_attachments) {
            if (!FillColorAttachmentInfo(textures, attach, out[out_count], out_formats[out_count])) return false;
            ++out_count;
        }
        return true;
    }
    if (desc.color_targets.size() > out.size()) return false;
    const LoadOp load_op = desc.clear_color ? LoadOp::Clear : LoadOp::Load;
    for (const TextureHandle th : desc.color_targets) {
        const ColorAttachmentDesc attachment{th, load_op, StoreOp::Store, desc.clear_value, false};
        if (!FillColorAttachmentInfo(textures, attachment, out[out_count], out_formats[out_count])) return false;
        ++out_count;
    }
    return true;
}

bool BuildDepthTarget(internal::ResourcePool<TextureRecord>& textures, const RenderPassDesc& desc,
                      SDL_GPUDepthStencilTargetInfo& out, TextureRecord*& out_rec) noexcept {
    out_rec = nullptr;
    DepthAttachmentDesc attach{};
    if (desc.depth_attachment.has_value()) {
        attach = *desc.depth_attachment;
    } else if (desc.depth_target) {
        attach.texture = desc.depth_target;
        attach.load_op = desc.clear_depth ? LoadOp::Clear : LoadOp::Load;
        attach.store_op = StoreOp::DontCare;
        attach.clear_depth = desc.clear_depth_value;
        attach.cycle = false;
    } else {
        return true;
    }
    if (!attach.texture) return true;
    out_rec = textures.get(
        internal::ResourcePool<TextureRecord>::HandleType{attach.texture.index, attach.texture.generation});
    if (out_rec == nullptr || out_rec->gpu_tex == nullptr || !IsDepthTextureFormat(out_rec->desc.format)) {
        return false;
    }
    out = SDL_GPUDepthStencilTargetInfo{};
    out.texture = out_rec->gpu_tex;
    out.clear_depth = attach.clear_depth;
    out.load_op = ToSdlLoadOp(attach.load_op);
    out.store_op = ToSdlStoreOp(attach.store_op);
    out.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    out.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    out.cycle = ResolveAttachmentCycle(attach.cycle, attach.load_op, false);
    return true;
}

void InvalidatePassTargets(internal::ResourcePool<TextureRecord>& textures, const RenderPassDesc& desc,
                           TextureRecord* depth_rec) noexcept {
    if (!desc.color_attachments.empty()) {
        for (const ColorAttachmentDesc& attach : desc.color_attachments) {
            if (auto* rec = textures.get(internal::ResourcePool<TextureRecord>::HandleType{
                    attach.texture.index, attach.texture.generation})) {
                InvalidateTextureContent(*rec);
            }
        }
    } else {
        for (const TextureHandle th : desc.color_targets) {
            if (auto* rec = textures.get(internal::ResourcePool<TextureRecord>::HandleType{th.index, th.generation})) {
                InvalidateTextureContent(*rec);
            }
        }
    }
    if (depth_rec != nullptr) {
        InvalidateTextureContent(*depth_rec);
    }
}

// Retires the previous render pass and folds any pending async-compute fence into the frame hash.
void ClosePreviousPass(CommandListRecord& cl) noexcept {
    if (cl.async_work_pending) {
        ++cl.stats.async_queue_syncs;
        cl.async_work_pending = false;
        if (cl.track_frame_hash) {
            FnvMixU64(cl.stats.frame_hash, kAsyncSyncHashTag ^ cl.stats.async_fence_value);
        }
    }
    if (cl.render_pass != nullptr) {
        SDL_EndGPURenderPass(cl.render_pass);
        cl.render_pass = nullptr;
    }
}

void ResetPassBindings(CommandListRecord& cl, const RenderPassDesc& desc, bool requested_native) noexcept {
    cl.in_pass = true;
    cl.pass_requested_native = requested_native;
    cl.pass_has_depth_target = false;
    cl.pass_color_target_count = 0u;
    cl.pass_color_formats = {};
    cl.has_gpu_pipeline_bound = false;
    cl.bound_pipeline = {};
    cl.bound_vb = {};
    cl.bound_vb_offset = 0u;
    cl.bound_ib = {};
    cl.bound_ib_offset = 0u;
    ++cl.stats.pass_count;
    if (cl.track_frame_hash) {
        FnvMixU64(cl.stats.frame_hash, core::HashStr64(desc.debug_name));
    }
}

[[nodiscard]] bool PassHasColorTargets(const RenderPassDesc& desc) noexcept {
    return !desc.color_attachments.empty() || !desc.color_targets.empty();
}

[[nodiscard]] bool PassHasDepthTarget(const RenderPassDesc& desc) noexcept {
    return (desc.depth_attachment.has_value() && desc.depth_attachment->texture.Valid()) ||
           static_cast<bool>(desc.depth_target);
}

void BeginNativeRenderPass(SDL_GPUDevice* gpu, internal::ResourcePool<TextureRecord>& textures, CommandListRecord& cl,
                           const RenderPassDesc& desc) {
    std::array<SDL_GPUColorTargetInfo, kMaxColorTargets> color_infos{};
    std::array<TextureFormat, kMaxColorTargets> color_formats{};
    u32 color_count = 0u;
    if (PassHasColorTargets(desc) && !BuildColorTargets(textures, desc, color_infos, color_formats, color_count))
        return;
    SDL_GPUDepthStencilTargetInfo depth_info{};
    TextureRecord* depth_rec = nullptr;
    if (!BuildDepthTarget(textures, desc, depth_info, depth_rec)) return;
    if (color_count == 0u && depth_rec == nullptr) return;
    if (cl.cmd_buf == nullptr) cl.cmd_buf = SDL_AcquireGPUCommandBuffer(gpu);
    if (cl.cmd_buf == nullptr) return;
    cl.render_pass = SDL_BeginGPURenderPass(cl.cmd_buf, color_count > 0u ? color_infos.data() : nullptr, color_count,
                                            depth_rec != nullptr ? &depth_info : nullptr);
    if (cl.render_pass == nullptr) return;
    cl.pass_has_depth_target = (depth_rec != nullptr);
    cl.pass_color_target_count = color_count;
    cl.pass_color_formats = color_formats;
    InvalidatePassTargets(textures, desc, depth_rec);
}

} // namespace

CommandListHandle Device::BeginCommandList(QueueKind queue) {
    CommandListRecord rec{};
    rec.queue = queue;
    rec.track_frame_hash = m_impl->track_frame_hash;
    rec.stats.frame_hash = rec.track_frame_hash ? core::kFnv1a64OffsetBasis : 0u;
    const auto raw = m_impl->cmd_lists.Create(std::move(rec));
    return CommandListHandle{raw.index, raw.generation};
}

void Device::CmdBarrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    internal::ValidateAndRecordBarrier(cl, m_impl->textures, barrier, cl != nullptr && cl->track_frame_hash);
}

void Device::CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->in_compute_pass) CmdEndComputePass(cmd);
    ClosePreviousPass(*cl);
    const bool requested_native = PassHasColorTargets(desc) || PassHasDepthTarget(desc);
    ResetPassBindings(*cl, desc, requested_native);
    if (m_impl->gpu == nullptr || !requested_native) return;
    BeginNativeRenderPass(m_impl->gpu, m_impl->textures, *cl, desc);
}

void Device::CmdSetViewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    if (cl->track_frame_hash) {
        FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
        FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
        FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
        FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
        FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
        FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
    }
    if (cl->render_pass != nullptr) {
        const SDL_GPUViewport vp{viewport.x,      viewport.y,         viewport.width,
                                 viewport.height, viewport.min_depth, viewport.max_depth};
        SDL_SetGPUViewport(cl->render_pass, &vp);
    }
}

bool Device::CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !internal::ValidScissorRect(scissor)) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) return false;
    if (const auto* pso = m_impl->pipelines.get(internal::ResourcePool<PipelineRecord>::HandleType{
            cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        return false;
    }
    if (cl->track_frame_hash) {
        FnvMixU64(cl->stats.frame_hash, kScissorHashTag);
        FnvMixU64(cl->stats.frame_hash, (static_cast<u64>(static_cast<u32>(scissor.x)) << kHighWordShiftBits) |
                                            static_cast<u64>(static_cast<u32>(scissor.y)));
        FnvMixU64(cl->stats.frame_hash,
                  (static_cast<u64>(scissor.width) << kHighWordShiftBits) | static_cast<u64>(scissor.height));
    }
    if (cl->render_pass != nullptr) {
        const SDL_Rect rect{scissor.x, scissor.y, static_cast<int>(scissor.width), static_cast<int>(scissor.height)};
        SDL_SetGPUScissor(cl->render_pass, &rect);
    }
    return true;
}

void Device::CmdEndPass(CommandListHandle cmd) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->has_gpu_pipeline_bound = false;
    cl->pass_requested_native = false;
    cl->pass_has_depth_target = false;
    cl->pass_color_target_count = 0u;
    cl->pass_color_formats = {};
    cl->in_pass = false;
}

FrameStats Device::Submit(CommandListHandle cmd) {
    const auto h = internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = m_impl->cmd_lists.get(h)) {
        if (cl->in_compute_pass) CmdEndComputePass(cmd);
        if (cl->queue == QueueKind::AsyncCompute || cl->async_work_pending) {
            if (cl->stats.async_fence_value == 0u) {
                cl->stats.async_fence_value = ++m_impl->async_fence_value;
            }
            ++cl->stats.async_queue_syncs;
            cl->async_work_pending = false;
        }
        if (cl->render_pass != nullptr) {
            SDL_EndGPURenderPass(cl->render_pass);
            cl->render_pass = nullptr;
        }
        if (cl->cmd_buf != nullptr) {
            // Never cancel a command buffer after swapchain acquire; always submit cleanly.
            if (cl->has_staged_uploads) {
                SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cl->cmd_buf);
                if (fence != nullptr) {
                    m_impl->TrackSubmittedTransferFence(fence, std::move(cl->transient_transfer_bufs),
                                                        cl->staged_bytes);
                } else {
                    cl->stats = {};
                }
            } else if (!SDL_SubmitGPUCommandBuffer(cl->cmd_buf)) {
                cl->stats = {};
            }
            cl->cmd_buf = nullptr;
        }
        for (const TextureHandle th : cl->transient_swapchain_handles) {
            (void)m_impl->textures.destroy(internal::ResourcePool<TextureRecord>::HandleType{th.index, th.generation});
        }
        cl->transient_swapchain_handles.clear();
        out = cl->stats;
    }
    (void)m_impl->cmd_lists.destroy(h);
    m_impl->RetireCompletedTransfers();
    return out;
}

u64 Device::CompletedAsyncFence() const noexcept {
    return m_impl->async_fence_value;
}

} // namespace rhi
