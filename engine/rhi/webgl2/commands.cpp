#include "../common/software_state.hpp"
#include "internal.hpp"

namespace rhi {

namespace {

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
    case BlendState::PremultipliedAlpha:
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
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

void BindGlVertexAttributesForSlot(const internal::PipelineRecord& pso, GLuint gl_buf, u32 slot, u32 offset) noexcept {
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

} // namespace

CommandListHandle Device::BeginCommandList(QueueKind queue) {
    return internal::SoftwareBeginCommandList<internal::CommandListRecord>(*m_impl, queue);
}

void Device::CmdBarrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    internal::ValidateAndRecordBarrier(cl, m_impl->textures, barrier, true);
}

void Device::CmdBeginPass(CommandListHandle cmd, const RenderPassDesc& desc) {
    const bool has_gl = m_impl->has_gl;
    internal::SoftwareBeginPass<internal::CommandListRecord>(*m_impl, cmd, desc, [has_gl](const RenderPassDesc& rp) {
        if (!has_gl || (!rp.clear_color && !rp.clear_depth)) return;
        GLbitfield mask = 0;
        if (rp.clear_color) {
            glClearColor(rp.clear_value.x, rp.clear_value.y, rp.clear_value.z, rp.clear_value.w);
            mask |= GL_COLOR_BUFFER_BIT;
        }
        if (rp.clear_depth) {
            glClearDepthf(rp.clear_depth_value);
            mask |= GL_DEPTH_BUFFER_BIT;
        }
        glClear(mask);
    });
}

void Device::CmdSetViewport(CommandListHandle cmd, const Viewport& viewport) {
    const bool has_gl = m_impl->has_gl;
    internal::SoftwareSetViewport<internal::CommandListRecord>(*m_impl, cmd, viewport, [has_gl](const Viewport& vp) {
        if (!has_gl) return;
        glViewport(static_cast<GLint>(vp.x), static_cast<GLint>(vp.y), static_cast<GLsizei>(vp.width),
                   static_cast<GLsizei>(vp.height));
    });
}

bool Device::CmdSetScissor(CommandListHandle cmd, const ScissorRect& scissor) {
    const bool has_gl = m_impl->has_gl;
    return internal::SoftwareSetScissor<internal::CommandListRecord>(
        *m_impl, cmd, scissor, [has_gl](const ScissorRect& sc) {
            if (!has_gl) return;
            glEnable(GL_SCISSOR_TEST);
            glScissor(sc.x, sc.y, static_cast<GLsizei>(sc.width), static_cast<GLsizei>(sc.height));
        });
}

void Device::CmdBindPipeline(CommandListHandle cmd, PipelineHandle pso) {
    const bool has_gl = m_impl->has_gl;
    internal::SoftwareBindPipeline<internal::CommandListRecord, internal::PipelineRecord>(
        *m_impl, cmd, pso, [has_gl](const internal::PipelineRecord& rec) {
            if (has_gl) ApplyGlBlendState(rec.enable_blend, rec.blend_state);
        });
}

void Device::CmdBindVertexBuffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = internal::ValidateBindVertexBuffer(cl, m_impl->buffers, buf, slot, offset, true);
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
        if (const auto* pso = m_impl->pipelines.get(internal::ResourcePool<internal::PipelineRecord>::HandleType{
                cl->bound_pipeline.index, cl->bound_pipeline.generation})) {
            BindGlVertexAttributesForSlot(*pso, rec->gl_id, slot, offset);
        }
    }
}

bool Device::CmdBindIndexBuffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const auto* rec = internal::ValidateBindIndexBuffer(
        cl, m_impl->buffers, buf, format, offset, [](const internal::BufferRecord&) noexcept { return true; }, true);
    if (rec == nullptr) return false;
    if (m_impl->has_gl && rec->gl_id != 0u) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, rec->gl_id);
    return true;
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
                                                                          internal::kWebGL2MaxFragmentSamplers);
}

void Device::CmdDraw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    const bool has_gl = m_impl->has_gl;
    internal::SoftwareDraw<internal::CommandListRecord>(
        *m_impl, cmd, vertex_count, instance_count, [has_gl](u32 vcount, u32 icount) {
            if (has_gl) {
                glDrawArraysInstanced(GL_TRIANGLES, 0, static_cast<GLsizei>(vcount), static_cast<GLsizei>(icount));
            }
        });
}

bool Device::CmdDrawIndexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                            i32 vertex_offset) {
    auto* cl = m_impl->cmd_lists.get(
        internal::ResourcePool<internal::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const bool has_gl = m_impl->has_gl;
    return internal::ValidateAndRecordIndexedDraw(
        cl, m_impl->pipelines, m_impl->buffers, index_count, instance_count, first_index, vertex_offset,
        [has_gl, cl, index_count, instance_count,
         first_index](const internal::PipelineRecord&, const internal::BufferRecord&, const internal::BufferRecord& ib,
                      const internal::IndexedRange&) noexcept {
            if (has_gl) {
                const GLenum gl_type = cl->bound_ib_format == IndexFormat::Uint16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
                const auto byte_off =
                    static_cast<uptr>(cl->bound_ib_offset) + static_cast<uptr>(first_index) * ib.desc.stride;
                glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(index_count), gl_type,
                                        reinterpret_cast<const void*>(byte_off), static_cast<GLsizei>(instance_count));
            }
            return true;
        },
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
                                                                         internal::kWebGL2MaxFragmentSamplers);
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
    const bool has_gl = m_impl->has_gl;
    return internal::SoftwareSubmitCommandList<internal::CommandListRecord>(*m_impl, cmd, [has_gl] {
        if (has_gl) glFlush();
    });
}

u64 Device::CompletedAsyncFence() const noexcept {
    return m_impl->async_fence_value;
}

} // namespace rhi
