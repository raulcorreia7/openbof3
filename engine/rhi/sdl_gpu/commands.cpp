// SDL_GPU command list lifecycle, render passes, barriers, viewport/scissor, and submission.
#include <engine/core/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <array>
#include <bit>
#include <utility>

namespace rhi {

using namespace detail;
using detail::FnvMixU64;

namespace {

constexpr usize kMaxColorTargets = 8u;
constexpr u64 kScissorHashTag = 0x5C15u;

bool BuildColorTargets(detail::ResourcePool<TextureRecord>& textures, const RenderPassDesc& desc,
                       std::array<SDL_GPUColorTargetInfo, kMaxColorTargets>& out, u32& out_count) {
    out_count = 0u;
    if (desc.color_targets.size() > out.size()) return false;
    for (const TextureHandle th : desc.color_targets) {
        auto* rec = textures.get(detail::ResourcePool<TextureRecord>::HandleType{th.index, th.generation});
        if (rec == nullptr || rec->gpu_tex == nullptr || !rec->desc.render_target ||
            rec->desc.format == TextureFormat::D32Float) {
            return false;
        }
        SDL_GPUColorTargetInfo ci{};
        ci.texture = rec->gpu_tex;
        ci.clear_color = SDL_FColor{desc.clear_value.x, desc.clear_value.y, desc.clear_value.z, desc.clear_value.w};
        ci.load_op = desc.clear_color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        ci.store_op = SDL_GPU_STOREOP_STORE;
        out[out_count++] = ci;
    }
    return true;
}

bool BuildDepthTarget(detail::ResourcePool<TextureRecord>& textures, const RenderPassDesc& desc,
                      SDL_GPUDepthStencilTargetInfo& out, TextureRecord*& out_rec) {
    out_rec = nullptr;
    if (!desc.depth_target) return true;
    out_rec = textures.get(
        detail::ResourcePool<TextureRecord>::HandleType{desc.depth_target.index, desc.depth_target.generation});
    if (out_rec == nullptr || out_rec->gpu_tex == nullptr || out_rec->desc.format != TextureFormat::D32Float) {
        return false;
    }
    out.texture = out_rec->gpu_tex;
    out.clear_depth = desc.clear_depth_value;
    out.load_op = desc.clear_depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    out.store_op = SDL_GPU_STOREOP_DONT_CARE;
    out.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    out.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    return true;
}

void InvalidatePassTargets(detail::ResourcePool<TextureRecord>& textures, const RenderPassDesc& desc,
                           TextureRecord* depth_rec) {
    for (const TextureHandle th : desc.color_targets) {
        if (auto* rec = textures.get(detail::ResourcePool<TextureRecord>::HandleType{th.index, th.generation})) {
            InvalidateTextureContent(*rec);
        }
    }
    if (depth_rec != nullptr) {
        InvalidateTextureContent(*depth_rec);
    }
}

} // namespace

CommandListHandle Device::BeginCommandList(QueueKind queue) {
    CommandListRecord rec{};
    rec.queue = queue;
    rec.stats.frame_hash = core::kFnv1a64OffsetBasis;
    const auto raw = m_impl->cmd_lists.Create(std::move(rec));
    return CommandListHandle{raw.index, raw.generation};
}

void Device::CmdBarrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    detail::ValidateAndRecordBarrier(cl, m_impl->textures, barrier);
}

void Device::CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->in_compute_pass) CmdEndComputePass(cmd);
    if (cl->async_work_pending) {
        ++cl->stats.async_queue_syncs;
        cl->async_work_pending = false;
        FnvMixU64(cl->stats.frame_hash, kAsyncSyncHashTag ^ cl->stats.async_fence_value);
    }
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->in_pass = true;
    cl->pass_requested_native = !desc.color_targets.empty() || static_cast<bool>(desc.depth_target);
    cl->has_gpu_pipeline_bound = false;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    ++cl->stats.pass_count;
    FnvMixU64(cl->stats.frame_hash, core::HashStr64(desc.debug_name));

    if (m_impl->gpu == nullptr || desc.color_targets.empty()) return;

    std::array<SDL_GPUColorTargetInfo, kMaxColorTargets> color_infos{};
    u32 color_count = 0u;
    if (!BuildColorTargets(m_impl->textures, desc, color_infos, color_count)) return;
    SDL_GPUDepthStencilTargetInfo depth_info{};
    TextureRecord* depth_rec = nullptr;
    if (!BuildDepthTarget(m_impl->textures, desc, depth_info, depth_rec)) return;
    const SDL_GPUDepthStencilTargetInfo* depth_ptr = depth_rec != nullptr ? &depth_info : nullptr;

    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(m_impl->gpu);
    }
    if (cl->cmd_buf == nullptr) return;
    cl->render_pass = SDL_BeginGPURenderPass(cl->cmd_buf, color_infos.data(), color_count, depth_ptr);
    if (cl->render_pass != nullptr) {
        InvalidatePassTargets(m_impl->textures, desc, depth_rec);
    }
}

void Device::CmdSetViewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
    if (cl->render_pass != nullptr) {
        const SDL_GPUViewport vp{viewport.x,      viewport.y,         viewport.width,
                                 viewport.height, viewport.min_depth, viewport.max_depth};
        SDL_SetGPUViewport(cl->render_pass, &vp);
    }
}

bool Device::CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::ValidScissorRect(scissor)) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) return false;
    if (const auto* pso = m_impl->pipelines.get(
            detail::ResourcePool<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        return false;
    }
    FnvMixU64(cl->stats.frame_hash, kScissorHashTag);
    FnvMixU64(cl->stats.frame_hash, (static_cast<u64>(static_cast<u32>(scissor.x)) << kHighWordShiftBits) |
                                        static_cast<u64>(static_cast<u32>(scissor.y)));
    FnvMixU64(cl->stats.frame_hash,
              (static_cast<u64>(scissor.width) << kHighWordShiftBits) | static_cast<u64>(scissor.height));
    if (cl->render_pass != nullptr) {
        const SDL_Rect rect{scissor.x, scissor.y, static_cast<int>(scissor.width), static_cast<int>(scissor.height)};
        SDL_SetGPUScissor(cl->render_pass, &rect);
    }
    return true;
}

void Device::CmdEndPass(CommandListHandle cmd) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->has_gpu_pipeline_bound = false;
    cl->pass_requested_native = false;
    cl->in_pass = false;
}

FrameStats Device::Submit(CommandListHandle cmd) {
    const auto h = detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation};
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
            if (!SDL_SubmitGPUCommandBuffer(cl->cmd_buf)) cl->stats = {};
            cl->cmd_buf = nullptr;
        }
        for (const TextureHandle th : cl->transient_swapchain_handles) {
            (void)m_impl->textures.destroy(detail::ResourcePool<TextureRecord>::HandleType{th.index, th.generation});
        }
        cl->transient_swapchain_handles.clear();
        out = cl->stats;
    }
    (void)m_impl->cmd_lists.destroy(h);
    return out;
}

u64 Device::CompletedAsyncFence() const noexcept {
    return m_impl->async_fence_value;
}

} // namespace rhi
