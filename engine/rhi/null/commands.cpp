#include <engine/core/hash.hpp>

#include "internal.hpp"

#include <ankerl/unordered_dense.h>
#include <bit>

namespace rhi {

using internal::FnvMixU64;

namespace {

constexpr u64 kVertexUniformTag = 0x7655u;
constexpr u64 kFragmentUniformTag = 0x6655u;
constexpr u64 kScissorTag = 0x5C15u;

bool PushUniform(internal::CommandListRecord* cl, u32 max_slots, u32 max_bytes, u64 tag, u32 slot,
                 ByteSpan data) noexcept {
    if (cl == nullptr || data.empty() || slot >= max_slots || data.size() > max_bytes) return false;
    FnvMixU64(cl->stats.frame_hash, tag ^ (u64{slot} << internal::kHighWordShiftBits) ^
                                        ankerl::unordered_dense::detail::hash_bytes(data.data(), data.size()));
    return true;
}

} // namespace

CommandListHandle Device::BeginCommandList(QueueKind queue) {
    internal::CommandListRecord rec{};
    rec.queue = queue;
    rec.stats.frame_hash = core::kFnv1a64OffsetBasis;
    const auto raw = m_impl->cmd_lists.Create(rec);
    return CommandListHandle{raw.index, raw.generation};
}

void Device::CmdBarrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    internal::ValidateAndRecordBarrier(cl, m_impl->textures, barrier, true);
}

void Device::CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->in_compute_pass) CmdEndComputePass(cmd);
    if (cl->async_work_pending) {
        ++cl->stats.async_queue_syncs;
        cl->async_work_pending = false;
        FnvMixU64(cl->stats.frame_hash, internal::kAsyncSyncHashTag ^ cl->stats.async_fence_value);
    }
    cl->in_pass = true;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    ++cl->stats.pass_count;
    FnvMixU64(cl->stats.frame_hash, core::HashStr64(desc.debug_name));
}

void Device::CmdSetViewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
}

bool Device::CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !internal::ValidScissorRect(scissor)) return false;
    FnvMixU64(cl->stats.frame_hash, kScissorTag);
    FnvMixU64(cl->stats.frame_hash, (static_cast<u64>(static_cast<u32>(scissor.x)) << internal::kHighWordShiftBits) |
                                        static_cast<u64>(static_cast<u32>(scissor.y)));
    FnvMixU64(cl->stats.frame_hash,
              (static_cast<u64>(scissor.width) << internal::kHighWordShiftBits) | static_cast<u64>(scissor.height));
    return true;
}

void Device::CmdBindPipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    if (const auto* rec = m_impl->pipelines.get(
            internal::ResourcePool<internal::PipelineRecord>::HandleType{pso.index, pso.generation})) {
        FnvMixU64(cl->stats.frame_hash, rec->cache_key);
    }
}

void Device::CmdBindVertexBuffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    (void)internal::ValidateBindVertexBuffer(cl, m_impl->buffers, buf, slot, offset, true);
}

bool Device::CmdBindIndexBuffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    return internal::ValidateBindIndexBuffer(
               cl, m_impl->buffers, buf, format, offset, [](const internal::BufferRecord&) noexcept { return true; },
               true) != nullptr;
}

bool Device::CmdPushVertexUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return PushUniform(cl, caps.max_vertex_uniform_slots, caps.max_uniform_slot_bytes, kVertexUniformTag, slot, data);
}

bool Device::CmdPushFragmentUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return PushUniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes, kFragmentUniformTag, slot,
                       data);
}

bool Device::CmdBindFragmentSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || slot >= internal::kNullMaxFragmentSamplers || !Valid(texture) ||
        !Valid(sampler)) {
        return false;
    }
    FnvMixU64(cl->stats.frame_hash, texture.Packed());
    FnvMixU64(cl->stats.frame_hash, sampler.Packed());
    FnvMixU64(cl->stats.frame_hash, slot);
    return true;
}

void Device::CmdDraw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    FnvMixU64(cl->stats.frame_hash, (u64{vertex_count} << internal::kHighWordShiftBits) | u64{instance_count});
}

bool Device::CmdDrawIndexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                            i32 vertex_offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    return internal::ValidateAndRecordIndexedDraw(
        cl, m_impl->pipelines, m_impl->buffers, index_count, instance_count, first_index, vertex_offset,
        [](const internal::PipelineRecord&, const internal::BufferRecord&, const internal::BufferRecord&,
           const internal::IndexedRange&) noexcept { return true; },
        true);
}

bool Device::CmdBeginComputePass(CommandListHandle cmd, const ComputePassDesc& desc) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    if (cl->in_pass) CmdEndPass(cmd);
    if (cl->in_compute_pass) CmdEndComputePass(cmd);
    cl->in_compute_pass = true;
    cl->compute_queue = desc.queue;
    cl->bound_compute_pipeline = {};
    ++cl->stats.compute_pass_count;
    FnvMixU64(cl->stats.frame_hash, internal::kComputePassHashTag ^ core::HashStr64(desc.debug_name));
    FnvMixU64(cl->stats.frame_hash, static_cast<u64>(desc.queue));
    return true;
}

void Device::CmdBindComputePipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_compute_pipeline = pso;
    if (const auto* rec = m_impl->pipelines.get(
            internal::ResourcePool<internal::PipelineRecord>::HandleType{pso.index, pso.generation})) {
        FnvMixU64(cl->stats.frame_hash, rec->cache_key);
    }
}

bool Device::CmdBindComputeSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* tex = m_impl->textures.get(
        internal::ResourcePool<internal::TextureRecord>::HandleType{texture.index, texture.generation});
    if (cl == nullptr || !cl->in_compute_pass || slot >= internal::kNullMaxFragmentSamplers || tex == nullptr ||
        !tex->desc.sampled || !Valid(sampler)) {
        return false;
    }
    FnvMixU64(cl->stats.frame_hash, internal::kComputeSamplerHashTag ^ texture.Packed() ^ sampler.Packed() ^ u64{slot});
    return true;
}

bool Device::CmdPushComputeUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return PushUniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes,
                       internal::kComputeUniformHashTag, slot, data);
}

void Device::CmdDispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    if (cl->in_compute_pass && cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    FnvMixU64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << internal::kDispatchGroupYShiftBits) ^
                                        (u64{group_z} << internal::kDispatchGroupZShiftBits));
}

bool Device::CmdDispatchIndirect(CommandListHandle cmd, BufferHandle buffer, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass || !Valid(cl->bound_compute_pipeline)) return false;
    const auto* buf = m_impl->buffers.get(
        internal::ResourcePool<internal::BufferRecord>::HandleType{buffer.index, buffer.generation});
    if (buf == nullptr || !internal::ValidIndirectDispatchBuffer(buf->desc, offset)) return false;
    ++cl->stats.dispatch_calls;
    ++cl->stats.indirect_dispatch_calls;
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    FnvMixU64(cl->stats.frame_hash, internal::kIndirectDispatchHashTag ^ buffer.Packed() ^ u64{offset});
    return true;
}

void Device::CmdEndComputePass(CommandListHandle cmd) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass) return;
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        cl->stats.async_fence_value = ++m_impl->async_fence_value;
        cl->async_work_pending = true;
    }
    cl->bound_compute_pipeline = {};
    cl->in_compute_pass = false;
}

void Device::CmdEndPass(CommandListHandle cmd) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = false;
}

FrameStats Device::Submit(CommandListHandle cmd) {
    const auto h = internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation};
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
        out = cl->stats;
    }
    (void)m_impl->cmd_lists.destroy(h);
    return out;
}

u64 Device::CompletedAsyncFence() const noexcept {
    return m_impl->async_fence_value;
}

} // namespace rhi
