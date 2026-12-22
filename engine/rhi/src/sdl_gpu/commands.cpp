// SDL_GPU command list lifecycle, render passes, barriers, viewport/scissor, and submission.
#include <engine/base/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <array>
#include <bit>
#include <utility>

namespace rhi {

using namespace detail;
using detail::fnv_mix_u64;

namespace {

bool build_color_targets(core::PoolArena<TextureRecord>& textures, const RenderPassDesc& desc,
                         std::array<SDL_GPUColorTargetInfo, 8>& out, u32& out_count) {
    out_count = 0u;
    if (desc.color_targets.size() > out.size()) return false;
    for (const TextureHandle th : desc.color_targets) {
        auto* rec = textures.get(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation});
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

bool build_depth_target(core::PoolArena<TextureRecord>& textures, const RenderPassDesc& desc,
                        SDL_GPUDepthStencilTargetInfo& out, TextureRecord*& out_rec) {
    out_rec = nullptr;
    if (!desc.depth_target) return true;
    out_rec =
        textures.get(core::PoolArena<TextureRecord>::HandleType{desc.depth_target.index, desc.depth_target.generation});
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

void invalidate_pass_targets(core::PoolArena<TextureRecord>& textures, const RenderPassDesc& desc,
                             TextureRecord* depth_rec) {
    for (const TextureHandle th : desc.color_targets) {
        if (auto* rec = textures.get(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation})) {
            invalidate_texture_content(*rec);
        }
    }
    if (depth_rec != nullptr) {
        invalidate_texture_content(*depth_rec);
    }
}

} // namespace

CommandListHandle Device::begin_command_list() {
    CommandListRecord rec{};
    rec.stats.frame_hash = core::fnv1a64_offset_basis;
    const auto raw = impl_->cmd_lists.create(std::move(rec));
    return CommandListHandle{raw.index, raw.generation};
}

void Device::cmd_barrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    detail::validate_and_record_barrier(cl, impl_->textures, barrier);
}

void Device::cmd_begin_pass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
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
    fnv_mix_u64(cl->stats.frame_hash, core::hash_str64(desc.debug_name));

    if (impl_->gpu == nullptr || desc.color_targets.empty()) return;

    std::array<SDL_GPUColorTargetInfo, 8> color_infos{};
    u32 color_count = 0u;
    if (!build_color_targets(impl_->textures, desc, color_infos, color_count)) return;
    SDL_GPUDepthStencilTargetInfo depth_info{};
    TextureRecord* depth_rec = nullptr;
    if (!build_depth_target(impl_->textures, desc, depth_info, depth_rec)) return;
    const SDL_GPUDepthStencilTargetInfo* depth_ptr = depth_rec != nullptr ? &depth_info : nullptr;

    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
    }
    if (cl->cmd_buf == nullptr) return;
    cl->render_pass = SDL_BeginGPURenderPass(cl->cmd_buf, color_infos.data(), color_count, depth_ptr);
    if (cl->render_pass != nullptr) {
        invalidate_pass_targets(impl_->textures, desc, depth_rec);
    }
}

void Device::cmd_set_viewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
    if (cl->render_pass != nullptr) {
        const SDL_GPUViewport vp{viewport.x,      viewport.y,         viewport.width,
                                 viewport.height, viewport.min_depth, viewport.max_depth};
        SDL_SetGPUViewport(cl->render_pass, &vp);
    }
}

bool Device::cmd_set_scissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::valid_scissor_rect(scissor)) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) return false;
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x5C15u);
    fnv_mix_u64(cl->stats.frame_hash,
                (static_cast<u64>(static_cast<u32>(scissor.x)) << 32u) | static_cast<u64>(static_cast<u32>(scissor.y)));
    fnv_mix_u64(cl->stats.frame_hash, (static_cast<u64>(scissor.width) << 32u) | static_cast<u64>(scissor.height));
    if (cl->render_pass != nullptr) {
        const SDL_Rect rect{scissor.x, scissor.y, static_cast<int>(scissor.width), static_cast<int>(scissor.height)};
        SDL_SetGPUScissor(cl->render_pass, &rect);
    }
    return true;
}

void Device::cmd_end_pass(CommandListHandle cmd) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->render_pass != nullptr) {
        SDL_EndGPURenderPass(cl->render_pass);
        cl->render_pass = nullptr;
    }
    cl->has_gpu_pipeline_bound = false;
    cl->pass_requested_native = false;
    cl->in_pass = false;
}

FrameStats Device::submit(CommandListHandle cmd) {
    const auto h = core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = impl_->cmd_lists.get(h)) {
        if (cl->render_pass != nullptr) {
            SDL_EndGPURenderPass(cl->render_pass);
            cl->render_pass = nullptr;
        }
        if (cl->cmd_buf != nullptr) {
            if (!SDL_SubmitGPUCommandBuffer(cl->cmd_buf)) cl->stats = {};
            cl->cmd_buf = nullptr;
        }
        for (const TextureHandle th : cl->transient_swapchain_handles) {
            (void)impl_->textures.destroy(core::PoolArena<TextureRecord>::HandleType{th.index, th.generation});
        }
        cl->transient_swapchain_handles.clear();
        out = cl->stats;
    }
    (void)impl_->cmd_lists.destroy(h);
    return out;
}

} // namespace rhi
