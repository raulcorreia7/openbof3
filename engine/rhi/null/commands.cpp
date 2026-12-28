#include "../common/software_state.hpp"
#include "internal.hpp"

namespace rhi {

CommandListHandle Device::BeginCommandList(QueueKind queue) {
    return internal::SoftwareBeginCommandList<internal::CommandListRecord>(*m_impl, queue);
}

void Device::CmdBarrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    internal::ValidateAndRecordBarrier(cl, m_impl->textures, barrier, true);
}

void Device::CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc) {
    internal::SoftwareBeginPass<internal::CommandListRecord>(*m_impl, cmd, desc);
}

void Device::CmdSetViewport(CommandListHandle cmd, const Viewport& viewport) {
    internal::SoftwareSetViewport<internal::CommandListRecord>(*m_impl, cmd, viewport);
}

bool Device::CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor) {
    return internal::SoftwareSetScissor<internal::CommandListRecord>(*m_impl, cmd, scissor);
}

void Device::CmdBindPipeline(CommandListHandle cmd, PipelineHandle pso) {
    internal::SoftwareBindPipeline<internal::CommandListRecord, internal::PipelineRecord>(*m_impl, cmd, pso);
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
    return internal::SoftwarePushUniform(cl, caps.max_vertex_uniform_slots, caps.max_uniform_slot_bytes,
                                         internal::kVertexUniformTag, slot, data);
}

bool Device::CmdPushFragmentUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return internal::SoftwarePushUniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes,
                                         internal::kFragmentUniformTag, slot, data);
}

bool Device::CmdBindFragmentSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    return internal::SoftwareBindFragmentSampler<internal::CommandListRecord, internal::TextureRecord,
                                                 internal::SamplerRecord>(*m_impl, cmd, texture, sampler, slot,
                                                                          internal::kNullMaxFragmentSamplers);
}

void Device::CmdDraw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    internal::SoftwareDraw<internal::CommandListRecord>(*m_impl, cmd, vertex_count, instance_count);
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
    return internal::SoftwareBeginComputePass<internal::CommandListRecord>(*m_impl, cmd, desc);
}

void Device::CmdBindComputePipeline(CommandListHandle cmd, PipelineHandle pso) {
    internal::SoftwareBindComputePipeline<internal::CommandListRecord, internal::PipelineRecord>(*m_impl, cmd, pso);
}

bool Device::CmdBindComputeSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    return internal::SoftwareBindComputeSampler<internal::CommandListRecord, internal::TextureRecord,
                                                internal::SamplerRecord>(*m_impl, cmd, texture, sampler, slot,
                                                                         internal::kNullMaxFragmentSamplers);
}

bool Device::CmdPushComputeUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities& caps = m_impl->cached_caps;
    return internal::SoftwarePushUniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes,
                                         internal::kComputeUniformHashTag, slot, data);
}

void Device::CmdDispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    internal::SoftwareDispatch<internal::CommandListRecord>(*m_impl, cmd, group_x, group_y, group_z);
}

bool Device::CmdDispatchIndirect(CommandListHandle cmd, BufferHandle buffer, u32 offset) {
    return internal::SoftwareDispatchIndirect<internal::CommandListRecord, internal::PipelineRecord,
                                              internal::BufferRecord>(*m_impl, cmd, buffer, offset);
}

void Device::CmdEndComputePass(CommandListHandle cmd) {
    internal::SoftwareEndComputePass<internal::CommandListRecord>(*m_impl, cmd);
}

void Device::CmdEndPass(CommandListHandle cmd) {
    internal::SoftwareEndPass<internal::CommandListRecord>(*m_impl, cmd);
}

FrameStats Device::Submit(CommandListHandle cmd) {
    return internal::SoftwareSubmitCommandList<internal::CommandListRecord>(*m_impl, cmd);
}

u64 Device::CompletedAsyncFence() const noexcept {
    return m_impl->async_fence_value;
}

} // namespace rhi
