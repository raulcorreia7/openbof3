// SDL_GPU pipeline/resource binding, uniform pushes, draws, and dispatches.
#include <engine/core/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <ankerl/unordered_dense.h>

namespace rhi {

using namespace internal;
using internal::FnvMixU64;

namespace {

constexpr u64 kVertexUniformHashTag = 0x7655u;
constexpr u64 kFragmentUniformHashTag = 0x6655u;

[[nodiscard]] bool ValidDrawState(const CommandListRecord* cl, u32 index_count, u32 instance_count) noexcept {
    if (cl == nullptr || !cl->in_pass || index_count == 0u || instance_count == 0u) return false;
    return !cl->pass_requested_native || cl->render_pass != nullptr;
}

[[nodiscard]] bool CanDrawGpuIndexed(const CommandListRecord& cl, const PipelineRecord& pso, const BufferRecord& vb,
                                     const BufferRecord& ib) noexcept {
    return cl.has_gpu_pipeline_bound && cl.render_pass != nullptr && pso.gpu_pipeline != nullptr &&
           vb.gpu_buf != nullptr && ib.gpu_buf != nullptr;
}

template <class PushFn>
bool PushUniformData(SDL_GPUDevice* gpu, CommandListRecord* cl, u32 slot, u32 max_slots, u32 max_bytes, ByteSpan data,
                     u64 hash_tag, PushFn&& push_fn) {
    if (cl == nullptr || gpu == nullptr || data.empty() || slot >= max_slots || data.size() > max_bytes) {
        return false;
    }
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(gpu);
        if (cl->cmd_buf == nullptr) return false;
    }
    push_fn(cl->cmd_buf, slot, data.data(), static_cast<Uint32>(data.size()));
    if (cl->track_frame_hash) {
        const u64 data_hash = ankerl::unordered_dense::detail::hash_bytes(data.data(), data.size());
        FnvMixU64(cl->stats.frame_hash, hash_tag ^ (u64{slot} << kHighWordShiftBits) ^ data_hash);
    }
    return true;
}

} // namespace

void Device::CmdBindPipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    cl->has_gpu_pipeline_bound = false;
    if (const auto* rec =
            m_impl->pipelines.get(internal::ResourcePool<PipelineRecord>::HandleType{pso.index, pso.generation})) {
        if (cl->track_frame_hash) {
            FnvMixU64(cl->stats.frame_hash, rec->cache_key);
        }
        if (cl->render_pass != nullptr && !rec->is_logical && rec->gpu_pipeline != nullptr &&
            rec->has_depth_target == cl->pass_has_depth_target) {
            SDL_BindGPUGraphicsPipeline(cl->render_pass, rec->gpu_pipeline);
            cl->has_gpu_pipeline_bound = true;
        }
    }
}

void Device::CmdBindVertexBuffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = internal::ValidateBindVertexBuffer(cl, m_impl->buffers, buf, slot, offset,
                                                         cl != nullptr && cl->track_frame_hash);
    if (rec == nullptr || cl->render_pass == nullptr || rec->gpu_buf == nullptr) return;
    SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
    SDL_BindGPUVertexBuffers(cl->render_pass, slot, &binding, 1u);
}

bool Device::CmdBindIndexBuffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) {
        internal::ClearIndexBinding(*cl);
        return false;
    }
    if (const auto* pso = m_impl->pipelines.get(internal::ResourcePool<PipelineRecord>::HandleType{
            cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        internal::ClearIndexBinding(*cl);
        return false;
    }
    const auto* rec = internal::ValidateBindIndexBuffer(
        cl, m_impl->buffers, buf, format, offset, [](const BufferRecord& r) noexcept { return r.gpu_buf != nullptr; },
        cl->track_frame_hash);
    if (rec == nullptr) return false;
    if (cl->render_pass != nullptr) {
        const SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
        const SDL_GPUIndexElementSize elem_size =
            format == IndexFormat::Uint16 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT;
        SDL_BindGPUIndexBuffer(cl->render_pass, &binding, elem_size);
    }
    return true;
}

bool Device::CmdPushVertexUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return PushUniformData(m_impl->gpu, cl, slot, caps.max_vertex_uniform_slots, caps.max_uniform_slot_bytes, data,
                           kVertexUniformHashTag, SDL_PushGPUVertexUniformData);
}

bool Device::CmdPushFragmentUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return PushUniformData(m_impl->gpu, cl, slot, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes, data,
                           kFragmentUniformHashTag, SDL_PushGPUFragmentUniformData);
}

bool Device::CmdBindFragmentSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->has_gpu_pipeline_bound || cl->render_pass == nullptr ||
        slot >= m_impl->cached_caps.max_fragment_samplers) {
        return false;
    }
    const auto* tex =
        m_impl->textures.get(internal::ResourcePool<TextureRecord>::HandleType{texture.index, texture.generation});
    const auto* smp =
        m_impl->samplers.get(internal::ResourcePool<SamplerRecord>::HandleType{sampler.index, sampler.generation});
    if (tex == nullptr || !tex->desc.sampled || tex->gpu_tex == nullptr || smp == nullptr ||
        smp->gpu_sampler == nullptr) {
        return false;
    }
    SDL_GPUTextureSamplerBinding binding{tex->gpu_tex, smp->gpu_sampler};
    SDL_BindGPUFragmentSamplers(cl->render_pass, slot, &binding, 1u);
    return true;
}

void Device::CmdDraw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    if (cl->track_frame_hash) {
        FnvMixU64(cl->stats.frame_hash, (u64{vertex_count} << kHighWordShiftBits) | u64{instance_count});
    }
    if (cl->render_pass != nullptr && cl->has_gpu_pipeline_bound) {
        SDL_DrawGPUPrimitives(cl->render_pass, vertex_count, instance_count, 0u, 0u);
    }
}

bool Device::CmdDrawIndexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                            i32 vertex_offset) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (!ValidDrawState(cl, index_count, instance_count)) return false;
    return internal::ValidateAndRecordIndexedDraw(
        cl, m_impl->pipelines, m_impl->buffers, index_count, instance_count, first_index, vertex_offset,
        [cl, index_count, instance_count, first_index, vertex_offset](
            const PipelineRecord& pso, const BufferRecord& vb, const BufferRecord& ib, const internal::IndexedRange&) {
            if (!pso.is_logical) {
                if (!CanDrawGpuIndexed(*cl, pso, vb, ib)) return false;
                SDL_DrawGPUIndexedPrimitives(cl->render_pass, index_count, instance_count, first_index, vertex_offset,
                                             0u);
            }
            return true;
        },
        cl->track_frame_hash);
}

void Device::CmdDispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    if (cl->in_compute_pass && cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    if (cl->compute_pass != nullptr && cl->has_gpu_compute_pipeline_bound) {
        SDL_DispatchGPUCompute(cl->compute_pass, group_x, group_y, group_z);
    }
    if (cl->track_frame_hash) {
        FnvMixU64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << kDispatchGroupYShiftBits) ^
                                            (u64{group_z} << kDispatchGroupZShiftBits));
    }
}

} // namespace rhi
