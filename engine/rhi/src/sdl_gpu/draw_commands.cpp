// SDL_GPU pipeline/resource binding, uniform pushes, draws, and dispatches.
#include <engine/base/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

namespace rhi {

using namespace detail;
using detail::fnv_mix_u64;

namespace {

[[nodiscard]] bool valid_draw_state(const CommandListRecord* cl, u32 index_count, u32 instance_count) noexcept {
    if (cl == nullptr || !cl->in_pass || index_count == 0u || instance_count == 0u) return false;
    return !cl->pass_requested_native || cl->render_pass != nullptr;
}

[[nodiscard]] bool can_draw_gpu_indexed(const CommandListRecord& cl, const PipelineRecord& pso, const BufferRecord& vb,
                                        const BufferRecord& ib) noexcept {
    return cl.has_gpu_pipeline_bound && cl.render_pass != nullptr && pso.gpu_pipeline != nullptr &&
           vb.gpu_buf != nullptr && ib.gpu_buf != nullptr;
}

template <class PushFn>
bool push_uniform_data(SDL_GPUDevice* gpu, CommandListRecord* cl, u32 slot, u32 max_slots, u32 max_bytes, ByteSpan data,
                       u64 hash_tag, PushFn&& push_fn) {
    if (cl == nullptr || gpu == nullptr || data.empty() || slot >= max_slots || data.size() > max_bytes) {
        return false;
    }
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(gpu);
        if (cl->cmd_buf == nullptr) return false;
    }
    push_fn(cl->cmd_buf, slot, data.data(), static_cast<Uint32>(data.size()));
    fnv_mix_u64(cl->stats.frame_hash, hash_tag ^ (u64{slot} << 32u) ^ core::fnv1a64(data));
    return true;
}

} // namespace

void Device::cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    cl->has_gpu_pipeline_bound = false;
    if (const auto* rec =
            impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation})) {
        fnv_mix_u64(cl->stats.frame_hash, rec->cache_key);
        if (cl->render_pass != nullptr && !rec->is_logical && rec->gpu_pipeline != nullptr) {
            SDL_BindGPUGraphicsPipeline(cl->render_pass, rec->gpu_pipeline);
            cl->has_gpu_pipeline_bound = true;
        }
    }
}

void Device::cmd_bind_vertex_buffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = detail::validate_bind_vertex_buffer(cl, impl_->buffers, buf, slot, offset);
    if (rec == nullptr || cl->render_pass == nullptr || rec->gpu_buf == nullptr) return;
    SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
    SDL_BindGPUVertexBuffers(cl->render_pass, slot, &binding, 1u);
}

bool Device::cmd_bind_index_buffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return false;
    if (cl->pass_requested_native && cl->render_pass == nullptr) {
        detail::clear_index_binding(*cl);
        return false;
    }
    if (const auto* pso = impl_->pipelines.get(
            core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
        pso != nullptr && !pso->is_logical && cl->render_pass == nullptr) {
        detail::clear_index_binding(*cl);
        return false;
    }
    const auto* rec = detail::validate_bind_index_buffer(
        cl, impl_->buffers, buf, format, offset, [](const BufferRecord& r) noexcept { return r.gpu_buf != nullptr; });
    if (rec == nullptr) return false;
    if (cl->render_pass != nullptr) {
        const SDL_GPUBufferBinding binding{rec->gpu_buf, offset};
        const SDL_GPUIndexElementSize elem_size =
            format == IndexFormat::Uint16 ? SDL_GPU_INDEXELEMENTSIZE_16BIT : SDL_GPU_INDEXELEMENTSIZE_32BIT;
        SDL_BindGPUIndexBuffer(cl->render_pass, &binding, elem_size);
    }
    return true;
}

bool Device::cmd_push_vertex_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    return push_uniform_data(impl_->gpu, cl, slot, caps.max_vertex_uniform_slots, caps.max_uniform_slot_bytes, data,
                             0x7655u, SDL_PushGPUVertexUniformData);
}

bool Device::cmd_push_fragment_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    return push_uniform_data(impl_->gpu, cl, slot, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes, data,
                             0x6655u, SDL_PushGPUFragmentUniformData);
}

bool Device::cmd_bind_fragment_sampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->has_gpu_pipeline_bound || cl->render_pass == nullptr || slot >= kSdlMaxFragmentSamplers) {
        return false;
    }
    const auto* tex =
        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{texture.index, texture.generation});
    const auto* smp =
        impl_->samplers.get(core::PoolArena<SamplerRecord>::HandleType{sampler.index, sampler.generation});
    if (tex == nullptr || !tex->desc.sampled || tex->gpu_tex == nullptr || smp == nullptr ||
        smp->gpu_sampler == nullptr)
        return false;
    SDL_GPUTextureSamplerBinding binding{tex->gpu_tex, smp->gpu_sampler};
    SDL_BindGPUFragmentSamplers(cl->render_pass, slot, &binding, 1u);
    return true;
}

void Device::cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    fnv_mix_u64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
    if (cl->render_pass != nullptr && cl->has_gpu_pipeline_bound) {
        SDL_DrawGPUPrimitives(cl->render_pass, vertex_count, instance_count, 0u, 0u);
    }
}

bool Device::cmd_draw_indexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                              i32 vertex_offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (!valid_draw_state(cl, index_count, instance_count)) return false;
    return detail::validate_and_record_indexed_draw(
        cl, impl_->pipelines, impl_->buffers, index_count, instance_count, first_index, vertex_offset,
        [cl, index_count, instance_count, first_index, vertex_offset](
            const PipelineRecord& pso, const BufferRecord& vb, const BufferRecord& ib, const detail::IndexedRange&) {
            if (!pso.is_logical) {
                if (!can_draw_gpu_indexed(*cl, pso, vb, ib)) return false;
                SDL_DrawGPUIndexedPrimitives(cl->render_pass, index_count, instance_count, first_index, vertex_offset,
                                             0u);
            }
            return true;
        });
}

void Device::cmd_dispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    fnv_mix_u64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << 21u) ^ (u64{group_z} << 42u));
}

} // namespace rhi
