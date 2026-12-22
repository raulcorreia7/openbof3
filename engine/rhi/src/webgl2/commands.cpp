#include <engine/base/hash.hpp>

#include "internal.hpp"

#include <bit>

namespace rhi {

using detail::fnv_mix_u64;

namespace {

constexpr u64 kVertexUniformTag = 0x7655u;
constexpr u64 kFragmentUniformTag = 0x6655u;
constexpr u64 kScissorTag = 0x5C15u;

bool push_uniform(detail::CommandListRecord* cl, u32 max_slots, u32 max_bytes, u64 tag, u32 slot,
                  ByteSpan data) noexcept {
    if (cl == nullptr || data.empty() || slot >= max_slots || data.size() > max_bytes) return false;
    fnv_mix_u64(cl->stats.frame_hash, tag ^ (u64{slot} << 32u) ^ core::fnv1a64(data));
    return true;
}

} // namespace

CommandListHandle Device::begin_command_list() {
    detail::CommandListRecord rec{};
    rec.stats.frame_hash = core::fnv1a64_offset_basis;
    const auto raw = impl_->cmd_lists.create(rec);
    return CommandListHandle{raw.index, raw.generation};
}

void Device::cmd_barrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    detail::validate_and_record_barrier(cl, impl_->textures, barrier);
}

void Device::cmd_begin_pass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = true;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    ++cl->stats.pass_count;
    fnv_mix_u64(cl->stats.frame_hash, core::hash_str64(desc.debug_name));
    if (impl_->has_gl && (desc.clear_color || desc.clear_depth)) {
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

void Device::cmd_set_viewport(CommandListHandle cmd, const Viewport& viewport) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    if (impl_->has_gl) {
        glViewport(static_cast<GLint>(viewport.x), static_cast<GLint>(viewport.y), static_cast<GLsizei>(viewport.width),
                   static_cast<GLsizei>(viewport.height));
    }
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    fnv_mix_u64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
}

bool Device::cmd_set_scissor(CommandListHandle cmd, const ScissorRect& scissor) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::valid_scissor_rect(scissor)) return false;
    if (impl_->has_gl) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(scissor.x, scissor.y, static_cast<GLsizei>(scissor.width), static_cast<GLsizei>(scissor.height));
    }
    fnv_mix_u64(cl->stats.frame_hash, kScissorTag);
    fnv_mix_u64(cl->stats.frame_hash,
                (static_cast<u64>(static_cast<u32>(scissor.x)) << 32u) | static_cast<u64>(static_cast<u32>(scissor.y)));
    fnv_mix_u64(cl->stats.frame_hash, (static_cast<u64>(scissor.width) << 32u) | static_cast<u64>(scissor.height));
    return true;
}

void Device::cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    if (const auto* rec =
            impl_->pipelines.get(core::PoolArena<detail::PipelineRecord>::HandleType{pso.index, pso.generation})) {
        fnv_mix_u64(cl->stats.frame_hash, rec->cache_key);
    }
}

void Device::cmd_bind_vertex_buffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    (void)detail::validate_bind_vertex_buffer(cl, impl_->buffers, buf, slot, offset);
}

bool Device::cmd_bind_index_buffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    return detail::validate_bind_index_buffer(cl, impl_->buffers, buf, format, offset,
                                              [](const detail::BufferRecord&) noexcept { return true; }) != nullptr;
}

bool Device::cmd_push_vertex_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    return push_uniform(cl, caps.max_vertex_uniform_slots, caps.max_uniform_slot_bytes, kVertexUniformTag, slot, data);
}

bool Device::cmd_push_fragment_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    return push_uniform(cl, caps.max_fragment_uniform_slots, caps.max_uniform_slot_bytes, kFragmentUniformTag, slot,
                        data);
}

bool Device::cmd_bind_fragment_sampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || slot >= detail::kWebGL2MaxFragmentSamplers || !valid(texture) ||
        !valid(sampler)) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, texture.packed());
    fnv_mix_u64(cl->stats.frame_hash, sampler.packed());
    fnv_mix_u64(cl->stats.frame_hash, slot);
    return true;
}

void Device::cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    fnv_mix_u64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
}

bool Device::cmd_draw_indexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                              i32 vertex_offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    return detail::validate_and_record_indexed_draw(
        cl, impl_->pipelines, impl_->buffers, index_count, instance_count, first_index, vertex_offset,
        [](const detail::PipelineRecord&, const detail::BufferRecord&, const detail::BufferRecord&,
           const detail::IndexedRange&) noexcept { return true; });
}

void Device::cmd_dispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    fnv_mix_u64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << 21u) ^ (u64{group_z} << 42u));
}

void Device::cmd_end_pass(CommandListHandle cmd) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = false;
}

FrameStats Device::submit(CommandListHandle cmd) {
    const auto h = core::PoolArena<detail::CommandListRecord>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = impl_->cmd_lists.get(h)) {
        out = cl->stats;
    }
    (void)impl_->cmd_lists.destroy(h);
    if (impl_->has_gl) {
        glFlush();
    }
    return out;
}

} // namespace rhi
