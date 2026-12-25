// SDL_GPU compute pipeline creation and compute pass recording.
#include <engine/core/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <array>

namespace rhi {

using namespace detail;
using detail::FnvMixU64;

namespace {

constexpr usize kMaxComputeStorageBindings = 8u;

bool CollectStorageTextureBindings(detail::ResourcePool<TextureRecord>& textures, Span<const StorageTextureBinding> src,
                                   std::array<SDL_GPUStorageTextureReadWriteBinding, kMaxComputeStorageBindings>& dst,
                                   u32& out_count) noexcept {
    if (src.size() > dst.size()) return false;
    out_count = 0u;
    for (const StorageTextureBinding& b : src) {
        auto* rec =
            textures.get(detail::ResourcePool<TextureRecord>::HandleType{b.texture.index, b.texture.generation});
        if (rec == nullptr || rec->gpu_tex == nullptr || !rec->desc.storage) return false;
        SDL_GPUStorageTextureReadWriteBinding binding{};
        binding.texture = rec->gpu_tex;
        binding.mip_level = b.mip_level;
        binding.layer = b.layer;
        binding.cycle = b.cycle;
        dst[out_count++] = binding;
    }
    return true;
}

bool CollectStorageBufferBindings(detail::ResourcePool<BufferRecord>& buffers, Span<const StorageBufferBinding> src,
                                  std::array<SDL_GPUStorageBufferReadWriteBinding, kMaxComputeStorageBindings>& dst,
                                  u32& out_count) noexcept {
    if (src.size() > dst.size()) return false;
    out_count = 0u;
    for (const StorageBufferBinding& b : src) {
        auto* rec = buffers.get(detail::ResourcePool<BufferRecord>::HandleType{b.buffer.index, b.buffer.generation});
        if (rec == nullptr || rec->gpu_buf == nullptr || rec->desc.usage != BufferUsage::StorageWrite) return false;
        SDL_GPUStorageBufferReadWriteBinding binding{};
        binding.buffer = rec->gpu_buf;
        binding.cycle = b.cycle;
        dst[out_count++] = binding;
    }
    return true;
}

void InvalidateComputeBindings(detail::ResourcePool<TextureRecord>& textures,
                               detail::ResourcePool<BufferRecord>& buffers, const ComputePassDesc& desc) noexcept {
    for (const StorageTextureBinding& b : desc.storage_textures) {
        if (auto* rec =
                textures.get(detail::ResourcePool<TextureRecord>::HandleType{b.texture.index, b.texture.generation})) {
            InvalidateTextureContent(*rec);
        }
    }
    for (const StorageBufferBinding& b : desc.storage_buffers) {
        if (auto* rec =
                buffers.get(detail::ResourcePool<BufferRecord>::HandleType{b.buffer.index, b.buffer.generation})) {
            InvalidateBufferContent(*rec);
        }
    }
}

} // namespace

PipelineHandle Device::CreateComputePipeline(const ComputePipelineDesc& desc) {
    if (m_impl->gpu == nullptr || desc.spirv.empty() || desc.threadcount_x == 0u || desc.threadcount_y == 0u ||
        desc.threadcount_z == 0u) {
        return {};
    }

    SDL_GPUComputePipelineCreateInfo info{};
    info.code_size = desc.spirv.size();
    info.code = reinterpret_cast<const Uint8*>(desc.spirv.data());
    info.entrypoint = desc.entry.empty() ? "main" : desc.entry.c_str();
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.num_samplers = desc.num_samplers;
    info.num_readonly_storage_textures = desc.num_readonly_storage_textures;
    info.num_readonly_storage_buffers = desc.num_readonly_storage_buffers;
    info.num_readwrite_storage_textures = desc.num_readwrite_storage_textures;
    info.num_readwrite_storage_buffers = desc.num_readwrite_storage_buffers;
    info.num_uniform_buffers = desc.num_uniform_buffers;
    info.threadcount_x = desc.threadcount_x;
    info.threadcount_y = desc.threadcount_y;
    info.threadcount_z = desc.threadcount_z;

    SDL_GPUComputePipeline* gpu_pipe = SDL_CreateGPUComputePipeline(m_impl->gpu, &info);
    if (gpu_pipe == nullptr) return {};

    PipelineDesc pd{};
    pd.shader_id = core::StrID{desc.debug_name.empty() ? "compute" : desc.debug_name};
    pd.shader_hash = ComputePipelineShaderHash(desc);
    pd.debug_name = desc.debug_name;
    const u64 key = ComputePsoKey(pd, Backend());

    const usize idx = m_impl->live_pipelines.size();
    const auto raw = m_impl->pipelines.Create(PipelineRecord{pd, key, {}, nullptr, gpu_pipe, 0u, false, true, idx});
    const PipelineHandle h{raw.index, raw.generation};
    m_impl->live_pipelines.push_back(h);
    return h;
}

bool Device::CmdBeginComputePass(CommandListHandle cmd, const ComputePassDesc& desc) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    std::array<SDL_GPUStorageTextureReadWriteBinding, kMaxComputeStorageBindings> tex_bindings{};
    std::array<SDL_GPUStorageBufferReadWriteBinding, kMaxComputeStorageBindings> buf_bindings{};
    u32 tex_count = 0u;
    u32 buf_count = 0u;
    if (!CollectStorageTextureBindings(m_impl->textures, desc.storage_textures, tex_bindings, tex_count) ||
        !CollectStorageBufferBindings(m_impl->buffers, desc.storage_buffers, buf_bindings, buf_count)) {
        return false;
    }
    if (cl->in_pass) CmdEndPass(cmd);
    if (cl->in_compute_pass) CmdEndComputePass(cmd);

    cl->in_compute_pass = true;
    cl->compute_queue = desc.queue;
    cl->bound_compute_pipeline = {};
    cl->has_gpu_compute_pipeline_bound = false;
    ++cl->stats.compute_pass_count;
    FnvMixU64(cl->stats.frame_hash, kComputePassHashTag ^ core::HashStr64(desc.debug_name));
    FnvMixU64(cl->stats.frame_hash, static_cast<u64>(desc.queue));

    if (m_impl->gpu == nullptr) return true;
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(m_impl->gpu);
    }
    if (cl->cmd_buf == nullptr) return false;

    const SDL_GPUStorageTextureReadWriteBinding* tex_ptr = tex_count > 0u ? tex_bindings.data() : nullptr;
    const SDL_GPUStorageBufferReadWriteBinding* buf_ptr = buf_count > 0u ? buf_bindings.data() : nullptr;
    cl->compute_pass = SDL_BeginGPUComputePass(cl->cmd_buf, tex_ptr, tex_count, buf_ptr, buf_count);
    if (cl->compute_pass == nullptr) return false;

    InvalidateComputeBindings(m_impl->textures, m_impl->buffers, desc);
    return true;
}

void Device::CmdBindComputePipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_compute_pipeline = pso;
    cl->has_gpu_compute_pipeline_bound = false;
    if (const auto* rec =
            m_impl->pipelines.get(detail::ResourcePool<PipelineRecord>::HandleType{pso.index, pso.generation})) {
        FnvMixU64(cl->stats.frame_hash, rec->cache_key);
        if (cl->compute_pass != nullptr && rec->is_compute && rec->gpu_compute_pipeline != nullptr) {
            SDL_BindGPUComputePipeline(cl->compute_pass, rec->gpu_compute_pipeline);
            cl->has_gpu_compute_pipeline_bound = true;
        }
    }
}

bool Device::CmdDispatchIndirect(CommandListHandle cmd, BufferHandle buffer, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass || !Valid(cl->bound_compute_pipeline)) return false;
    const auto* buf =
        m_impl->buffers.get(detail::ResourcePool<BufferRecord>::HandleType{buffer.index, buffer.generation});
    if (buf == nullptr || !ValidIndirectDispatchBuffer(buf->desc, offset)) return false;
    if (cl->compute_pass != nullptr && cl->has_gpu_compute_pipeline_bound && buf->gpu_buf != nullptr) {
        SDL_DispatchGPUComputeIndirect(cl->compute_pass, buf->gpu_buf, offset);
    }
    ++cl->stats.dispatch_calls;
    ++cl->stats.indirect_dispatch_calls;
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    FnvMixU64(cl->stats.frame_hash, kIndirectDispatchHashTag ^ buffer.Packed() ^ u64{offset});
    return true;
}

void Device::CmdEndComputePass(CommandListHandle cmd) {
    auto* cl = m_impl->cmd_lists.get(detail::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass) return;
    if (cl->compute_pass != nullptr) {
        SDL_EndGPUComputePass(cl->compute_pass);
        cl->compute_pass = nullptr;
    }
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        cl->stats.async_fence_value = ++m_impl->async_fence_value;
        cl->async_work_pending = true;
    }
    cl->bound_compute_pipeline = {};
    cl->has_gpu_compute_pipeline_bound = false;
    cl->in_compute_pass = false;
}

} // namespace rhi
