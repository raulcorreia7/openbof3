#include <engine/core/hash.hpp>

#include "internal.hpp"

#include <bit>

namespace rhi {

using detail::FnvMixU64;

namespace {

constexpr u64 kVertexUniformTag = 0x7655u;
constexpr u64 kFragmentUniformTag = 0x6655u;
constexpr u64 kScissorTag = 0x5C15u;

[[nodiscard]] GLint VertexFormatComponents(VertexFormat fmt) noexcept {
    switch (fmt) {
    case VertexFormat::Float2:
        return 2;
    case VertexFormat::Float3:
        return 3;
    case VertexFormat::Float4:
        return 4;
    }
    return 2;
}

void ApplyGlBlendState(bool enable_blend, BlendState blend_state) noexcept {
    if (!enable_blend) {
        glDisable(GL_BLEND);
        return;
    }
    glEnable(GL_BLEND);
    switch (blend_state) {
    case BlendState::Alpha:
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
        break;
    case BlendState::Subtractive:
        glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
        break;
    }
}

void BindGlVertexAttributesForSlot(const detail::PipelineRecord& pso, GLuint gl_buf, u32 slot, u32 offset) noexcept {
    const u32 stride = slot == 0u ? pso.vertex_stride : pso.instance_stride;
    if (gl_buf == 0u || stride == 0u) return;
    glBindBuffer(GL_ARRAY_BUFFER, gl_buf);
    for (const VertexAttributeDesc& attr : pso.vertex_attributes) {
        if (attr.buffer_slot != slot) continue;
        glEnableVertexAttribArray(attr.location);
        const auto byte_off = static_cast<uptr>(offset) + static_cast<uptr>(attr.offset);
        glVertexAttribPointer(attr.location, VertexFormatComponents(attr.format), GL_FLOAT, GL_FALSE,
                              static_cast<GLsizei>(stride), reinterpret_cast<const void*>(byte_off));
        const GLuint divisor = (attr.instanced || slot > 0u) ? 1u : 0u;
        glVertexAttribDivisor(attr.location, divisor);
    }
}

bool push_uniform(detail::CommandListRecord* cl, u32 max_slots, u32 max_bytes, u64 tag, u32 slot,
                  ByteSpan data) noexcept {
    if (cl == nullptr || data.empty() || slot >= max_slots || data.size() > max_bytes) return false;
    FnvMixU64(cl->stats.frame_hash,
              tag ^ (u64{slot} << 32u) ^ ankerl::unordered_dense::detail::hash_bytes(data.data(), data.size()));
    return true;
}

} // namespace

CommandListHandle Device::BeginCommandList(QueueKind queue) {
    detail::CommandListRecord rec{};
    rec.queue = queue;
    rec.stats.frame_hash = core::kFnv1a64OffsetBasis;
    const auto raw = m_impl->cmd_lists.Create(rec);
    return CommandListHandle{raw.index, raw.generation};
}

void Device::CmdBarrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    detail::ValidateAndRecordBarrier(cl, m_impl->textures, barrier);
}

void Device::CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->in_compute_pass) CmdEndComputePass(cmd);
    if (cl->async_work_pending) {
        ++cl->stats.async_queue_syncs;
        cl->async_work_pending = false;
        FnvMixU64(cl->stats.frame_hash, detail::kAsyncSyncHashTag ^ cl->stats.async_fence_value);
    }
    cl->in_pass = true;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    cl->bound_instance_vb = {};
    cl->bound_instance_vb_offset = 0u;
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    ++cl->stats.pass_count;
    FnvMixU64(cl->stats.frame_hash, core::HashStr64(desc.debug_name));
    if (m_impl->has_gl && (desc.clear_color || desc.clear_depth)) {
        GLbitfield mask = 0;
        if (desc.clear_color) {
            glClearColor(desc.clear_value.x, desc.clear_value.y, desc.clear_value.z, desc.clear_value.w);
            mask |= GL_COLOR_BUFFER_BIT;
        }
        if (desc.clear_depth) {
            glClearDepthf(desc.clear_depth_value);
            mask |= GL_DEPTH_BUFFER_BIT;
        }
        glClear(mask);
    }
}

void Device::CmdSetViewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    if (m_impl->has_gl) {
        glViewport(static_cast<GLint>(viewport.x), static_cast<GLint>(viewport.y), static_cast<GLsizei>(viewport.width),
                   static_cast<GLsizei>(viewport.height));
    }
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
}

bool Device::CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::ValidScissorRect(scissor)) return false;
    if (m_impl->has_gl) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(scissor.x, scissor.y, static_cast<GLsizei>(scissor.width), static_cast<GLsizei>(scissor.height));
    }
    FnvMixU64(cl->stats.frame_hash, kScissorTag);
    FnvMixU64(cl->stats.frame_hash,
              (static_cast<u64>(static_cast<u32>(scissor.x)) << 32u) | static_cast<u64>(static_cast<u32>(scissor.y)));
    FnvMixU64(cl->stats.frame_hash, (static_cast<u64>(scissor.width) << 32u) | static_cast<u64>(scissor.height));
    return true;
}

void Device::CmdBindPipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    if (const auto* rec = m_impl->pipelines.get(
            detail::ResourcePool<detail::PipelineRecord>::HandleType{pso.index, pso.generation})) {
        FnvMixU64(cl->stats.frame_hash, rec->cache_key);
        if (m_impl->has_gl) {
            ApplyGlBlendState(rec->enable_blend, rec->blend_state);
        }
    }
}

void Device::CmdBindVertexBuffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = detail::ValidateBindVertexBuffer(cl, m_impl->buffers, buf, slot, offset);
    if (rec == nullptr) {
        if (cl != nullptr && slot == 1u) {
            cl->bound_instance_vb = {};
            cl->bound_instance_vb_offset = 0u;
        }
        return;
    }
    if (slot == 1u) {
        cl->bound_instance_vb = buf;
        cl->bound_instance_vb_offset = offset;
    }
    if (m_impl->has_gl) {
        if (const auto* pso = m_impl->pipelines.get(detail::ResourcePool<detail::PipelineRecord>::HandleType{
                cl->bound_pipeline.index, cl->bound_pipeline.generation})) {
            BindGlVertexAttributesForSlot(*pso, rec->gl_id, slot, offset);
        }
    }
}

bool Device::CmdBindIndexBuffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = detail::ValidateBindIndexBuffer(cl, m_impl->buffers, buf, format, offset,
                                                      [](const detail::BufferRecord&) noexcept { return true; });
    if (rec == nullptr) return false;
    if (m_impl->has_gl && rec->gl_id != 0u) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, rec->gl_id);
    }
    return true;
}

bool Device::CmdPushVertexUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = Capabilities();
    return push_uniform(cl, caps.max_vertex_uniform_slots, caps.max_uniform_slot_bytes, kVertexUniformTag, slot, data);
}

bool Device::CmdPushFragmentUniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = Capabilities();
    return push_uniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes, kFragmentUniformTag, slot,
                        data);
}

bool Device::CmdBindFragmentSampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || slot >= detail::kWebGL2MaxFragmentSamplers || !Valid(texture) ||
        !Valid(sampler)) {
        return false;
    }
    FnvMixU64(cl->stats.frame_hash, texture.Packed());
    FnvMixU64(cl->stats.frame_hash, sampler.Packed());
    FnvMixU64(cl->stats.frame_hash, slot);
    return true;
}

void Device::CmdDraw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    FnvMixU64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
    if (m_impl->has_gl) {
        glDrawArraysInstanced(GL_TRIANGLES, 0, static_cast<GLsizei>(vertex_count),
                              static_cast<GLsizei>(instance_count));
    }
}

bool Device::CmdDrawIndexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                            i32 vertex_offset) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const bool has_gl = m_impl->has_gl;
    return detail::ValidateAndRecordIndexedDraw(
        cl, m_impl->pipelines, m_impl->buffers, index_count, instance_count, first_index, vertex_offset,
        [has_gl, cl, index_count, instance_count,
         first_index](const detail::PipelineRecord&, const detail::BufferRecord&, const detail::BufferRecord& ib,
                      const detail::IndexedRange&) noexcept {
            if (has_gl) {
                const GLenum gl_type = cl->bound_ib_format == IndexFormat::Uint16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
                const auto byte_off =
                    static_cast<uptr>(cl->bound_ib_offset) + static_cast<uptr>(first_index) * ib.desc.stride;
                glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(index_count), gl_type,
                                        reinterpret_cast<const void*>(byte_off), static_cast<GLsizei>(instance_count));
            }
            return true;
        });
}

bool Device::CmdBeginComputePass(CommandListHandle cmd, const ComputePassDesc& desc) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    if (cl->in_pass) CmdEndPass(cmd);
    if (cl->in_compute_pass) CmdEndComputePass(cmd);
    cl->in_compute_pass = true;
    cl->compute_queue = desc.queue;
    cl->bound_compute_pipeline = {};
    ++cl->stats.compute_pass_count;
    FnvMixU64(cl->stats.frame_hash, detail::kComputePassHashTag ^ core::HashStr64(desc.debug_name));
    FnvMixU64(cl->stats.frame_hash, static_cast<u64>(desc.queue));
    return true;
}

void Device::CmdBindComputePipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_compute_pipeline = pso;
    if (const auto* rec = m_impl->pipelines.get(
            detail::ResourcePool<detail::PipelineRecord>::HandleType{pso.index, pso.generation})) {
        FnvMixU64(cl->stats.frame_hash, rec->cache_key);
    }
}

void Device::CmdDispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    if (cl->in_compute_pass && cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    FnvMixU64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << detail::kDispatchGroupYShiftBits) ^
                                        (u64{group_z} << detail::kDispatchGroupZShiftBits));
}

bool Device::CmdDispatchIndirect(CommandListHandle cmd, BufferHandle buffer, u32 offset) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass || !Valid(cl->bound_compute_pipeline)) return false;
    const auto* buf =
        m_impl->buffers.get(detail::ResourcePool<detail::BufferRecord>::HandleType{buffer.index, buffer.generation});
    if (buf == nullptr || !detail::ValidIndirectDispatchBuffer(buf->desc, offset)) return false;
    ++cl->stats.dispatch_calls;
    ++cl->stats.indirect_dispatch_calls;
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    FnvMixU64(cl->stats.frame_hash, detail::kIndirectDispatchHashTag ^ buffer.Packed() ^ u64{offset});
    return true;
}

void Device::CmdEndComputePass(CommandListHandle cmd) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass) return;
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        cl->stats.async_fence_value = ++m_impl->async_fence_value;
        cl->async_work_pending = true;
    }
    cl->bound_compute_pipeline = {};
    cl->in_compute_pass = false;
}

void Device::CmdEndPass(CommandListHandle cmd) {
    auto* cl =
        m_impl->cmd_lists.get(detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = false;
}

FrameStats Device::Submit(CommandListHandle cmd) {
    const auto h = detail::ResourcePool<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation};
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
    if (m_impl->has_gl) {
        glFlush();
    }
    return out;
}

u64 Device::CompletedAsyncFence() const noexcept {
    return m_impl->async_fence_value;
}

} // namespace rhi
