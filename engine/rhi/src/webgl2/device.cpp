// Emscripten WebGL2 Render Hardware Interface (RHI) backend.
// Uses real WebGL2 when a browser #canvas is present and degrades cleanly to
// deterministic state tracking when running headless under Node.js.
#include <engine/base/hash.hpp>
#include <engine/base/slot_pool.hpp>
#include <engine/rhi/rhi.hpp>

#include "../draw.hpp"

#include <GLES3/gl3.h>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <emscripten/html5.h>
#include <limits>

namespace rhi {

namespace {

constexpr u32 kMaxFragmentSamplers = 8u;
constexpr u32 kMaxUniformSlots = 4u;
constexpr u32 kMaxUniformBytes = 64u;

using detail::fnv_mix_u64;

struct BufferRecord {
    BufferDesc desc;
    GLuint gl_id = 0;
    std::vector<byte> data;
    u64 content_hash = 0;
    bool has_content = false;
};

struct TextureRecord {
    TextureDesc desc;
    GLuint gl_id = 0;
    ResourceState state = ResourceState::Undefined;
    std::vector<byte> pixels;
    u64 content_hash = 0;
    bool has_content = false;
};

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0;
    std::vector<byte> cache_blob;
    u32 vertex_stride = 0;
};

struct SamplerRecord {
    SamplerDesc desc;
};

struct CommandListRecord {
    bool in_pass = false;
    PipelineHandle bound_pipeline{};
    BufferHandle bound_vb{};
    u32 bound_vb_offset = 0;
    BufferHandle bound_ib{};
    IndexFormat bound_ib_format = IndexFormat::Uint32;
    u32 bound_ib_offset = 0;
    FrameStats stats{};
};

GLenum buffer_target(BufferUsage usage) noexcept {
    switch (usage) {
    case BufferUsage::Index:
        return GL_ELEMENT_ARRAY_BUFFER;
    case BufferUsage::Uniform:
        return GL_UNIFORM_BUFFER;
    case BufferUsage::Vertex:
        return GL_ARRAY_BUFFER;
    }
    return GL_ARRAY_BUFFER;
}

} // namespace

struct Device::Impl {
    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE gl_ctx = 0;
    bool has_gl = false;
    bool ray_queries_supported = false;

    core::PoolArena<BufferRecord> buffers;
    core::PoolArena<TextureRecord> textures;
    core::PoolArena<PipelineRecord> pipelines;
    core::PoolArena<SamplerRecord> samplers;
    core::PoolArena<CommandListRecord> cmd_lists;

    std::vector<u64> bindless_table;
    ankerl::unordered_dense::map<u64, std::vector<byte>> pso_cache;
    bool upload_batch_active = false;
    u32 batch_pending_ops = 0;
    UploadStats upload_stats{};

    Impl() {
        EmscriptenWebGLContextAttributes attrs{};
        emscripten_webgl_init_context_attributes(&attrs);
        attrs.majorVersion = 2;
        attrs.minorVersion = 0;
        attrs.depth = EM_TRUE;
        attrs.alpha = EM_FALSE;
        attrs.antialias = EM_FALSE;
        attrs.preserveDrawingBuffer = EM_FALSE;

        const EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attrs);
        if (ctx > 0 && emscripten_webgl_make_context_current(ctx) == EMSCRIPTEN_RESULT_SUCCESS) {
            gl_ctx = ctx;
            has_gl = true;
        }
    }

    ~Impl() {
        if (has_gl && gl_ctx > 0) {
            emscripten_webgl_destroy_context(gl_ctx);
            gl_ctx = 0;
            has_gl = false;
        }
    }
};

Device::Device() : impl_(std::make_unique<Impl>()) {}

Device::~Device() = default;

RHIBackendKind Device::backend() noexcept {
    return RHIBackendKind::WebGL2;
}

DeviceCapabilities Device::capabilities() noexcept {
    return DeviceCapabilities{
        kMaxFragmentSamplers, kMaxUniformSlots, kMaxUniformSlots, kMaxUniformBytes, true, false, true};
}

StrView Device::driver_name() const noexcept {
    if (impl_ == nullptr) return "unavailable";
    return impl_->has_gl ? "webgl2" : "webgl2-headless";
}

bool Device::is_ready() const noexcept {
    return impl_ != nullptr;
}

bool Device::supports_ray_queries() const noexcept {
    return impl_->ray_queries_supported;
}

void Device::set_ray_query_support(bool supported) noexcept {
    impl_->ray_queries_supported = supported;
}

BufferHandle Device::create_buffer(const BufferDesc& desc) {
    if (desc.size == 0u) return {};
    if (desc.usage == BufferUsage::Index &&
        ((desc.stride != 2u && desc.stride != 4u) || (desc.size % desc.stride) != 0u)) {
        return {};
    }
    GLuint id = 0;
    if (impl_->has_gl) {
        glGenBuffers(1, &id);
    }
    const auto raw = impl_->buffers.create(BufferRecord{desc, id, {}, 0, false});
    return BufferHandle{raw.index, raw.generation};
}

void Device::destroy_buffer(BufferHandle h) {
    const auto ph = core::PoolArena<BufferRecord>::HandleType{h.index, h.generation};
    if (const auto* rec = impl_->buffers.get(ph)) {
        if (impl_->has_gl && rec->gl_id != 0) {
            glDeleteBuffers(1, &rec->gl_id);
        }
    }
    (void)impl_->buffers.destroy(ph);
}

bool Device::valid(BufferHandle h) const noexcept {
    return impl_->buffers.alive(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::upload_buffer(BufferHandle h, ByteSpan data) {
    auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    const u64 hash = core::fnv1a64(data);
    if (rec->has_content && rec->data.size() == data.size() && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->data.assign(data.begin(), data.end());
    rec->content_hash = hash;
    rec->has_content = true;
    if (impl_->has_gl && rec->gl_id != 0) {
        const GLenum target = buffer_target(rec->desc.usage);
        glBindBuffer(target, rec->gl_id);
        glBufferData(target, static_cast<GLsizeiptr>(data.size()), data.data(), GL_DYNAMIC_DRAW);
    }
    ++impl_->upload_stats.buffer_uploads;
    impl_->upload_stats.bytes_uploaded += data.size();
    if (impl_->upload_batch_active) {
        ++impl_->batch_pending_ops;
    } else {
        ++impl_->upload_stats.staging_submits;
    }
    return true;
}

void Device::begin_upload_batch() {
    impl_->upload_batch_active = true;
    impl_->batch_pending_ops = 0u;
}

bool Device::end_upload_batch() {
    impl_->upload_batch_active = false;
    if (impl_->batch_pending_ops > 0u) {
        ++impl_->upload_stats.staging_submits;
        impl_->batch_pending_ops = 0u;
    }
    return true;
}

UploadStats Device::upload_stats() const noexcept {
    return impl_->upload_stats;
}

void Device::reset_upload_stats() noexcept {
    impl_->upload_stats = {};
}

TextureHandle Device::create_texture(const TextureDesc& desc) {
    GLuint id = 0;
    if (impl_->has_gl) {
        glGenTextures(1, &id);
    }
    const auto raw = impl_->textures.create(TextureRecord{desc, id, ResourceState::Undefined, {}, 0, false});
    return TextureHandle{raw.index, raw.generation};
}

void Device::destroy_texture(TextureHandle h) {
    const auto ph = core::PoolArena<TextureRecord>::HandleType{h.index, h.generation};
    if (const auto* rec = impl_->textures.get(ph)) {
        if (impl_->has_gl && rec->gl_id != 0) {
            glDeleteTextures(1, &rec->gl_id);
        }
    }
    (void)impl_->textures.destroy(ph);
}

bool Device::valid(TextureHandle h) const noexcept {
    return impl_->textures.alive(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::texture_state(TextureHandle h) const noexcept {
    const auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::upload_pixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = core::fnv1a64(bytes);
    if (rec->has_content && rec->pixels.size() == expected && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->pixels.assign(bytes.begin(), bytes.end());
    rec->content_hash = hash;
    rec->has_content = true;
    if (impl_->has_gl && rec->gl_id != 0) {
        glBindTexture(GL_TEXTURE_2D, rec->gl_id);
        const GLint internal_fmt = format == TextureFormat::R8Unorm ? GL_R8 : GL_RGBA8;
        const GLenum upload_fmt = format == TextureFormat::R8Unorm ? GL_RED : GL_RGBA;
        glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, static_cast<GLsizei>(rec->desc.width),
                     static_cast<GLsizei>(rec->desc.height), 0, upload_fmt, GL_UNSIGNED_BYTE, bytes.data());
    }
    ++impl_->upload_stats.texture_uploads;
    impl_->upload_stats.bytes_uploaded += expected;
    if (impl_->upload_batch_active) {
        ++impl_->batch_pending_ops;
    } else {
        ++impl_->upload_stats.staging_submits;
    }
    return true;
}

bool Device::download_texture_rgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    const auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != TextureFormat::RGBA8Unorm) return false;
    const usize expected = static_cast<usize>(rec->desc.width) * rec->desc.height * 4u;
    if (rec->pixels.size() == expected) {
        out_rgba = rec->pixels;
    } else {
        out_rgba.assign(expected, byte{0});
    }
    return true;
}

u64 Device::compute_pso_key(const PipelineDesc& desc, RHIBackendKind backend_kind) noexcept {
    u64 h = core::fnv1a64_offset_basis;
    fnv_mix_u64(h, desc.shader_id.hash);
    fnv_mix_u64(h, desc.shader_hash);
    fnv_mix_u64(h, static_cast<u64>(backend_kind));
    return h;
}

PipelineHandle Device::create_pipeline(const PipelineDesc& desc) {
    const u64 key = compute_pso_key(desc, backend());
    std::vector<byte> blob;
    if (const auto it = impl_->pso_cache.find(key); it != impl_->pso_cache.end()) {
        blob = it->second;
    } else {
        blob.resize(sizeof(u64));
        for (usize i = 0; i < sizeof(u64); ++i) {
            blob[i] = static_cast<byte>((key >> (i * 8)) & 0xFFu);
        }
        impl_->pso_cache.emplace(key, blob);
    }
    const auto raw = impl_->pipelines.create(PipelineRecord{desc, key, std::move(blob), 0});
    return PipelineHandle{raw.index, raw.generation};
}

PipelineHandle Device::create_graphics_pipeline(const GraphicsPipelineDesc& desc) {
    const DeviceCapabilities caps = capabilities();
    if (desc.num_fragment_samplers > caps.max_fragment_samplers ||
        desc.num_vertex_uniform_buffers > caps.max_vertex_uniform_slots ||
        desc.num_fragment_uniform_buffers > caps.max_fragment_uniform_slots) {
        return {};
    }
    PipelineDesc pd{};
    pd.shader_id = core::StrID{desc.debug_name.empty() ? "graphics" : desc.debug_name};
    pd.shader_hash = core::fnv1a64(desc.vertex_spirv);
    fnv_mix_u64(pd.shader_hash, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    pd.debug_name = desc.debug_name;
    const PipelineHandle h = create_pipeline(pd);
    if (auto* rec = impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation})) {
        rec->vertex_stride = desc.vertex_stride;
    }
    return h;
}

void Device::destroy_pipeline(PipelineHandle h) {
    (void)impl_->pipelines.destroy(core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(PipelineHandle h) const noexcept {
    return impl_->pipelines.alive(core::PoolArena<PipelineRecord>::HandleType{h.index, h.generation});
}

SamplerHandle Device::create_sampler(const SamplerDesc& desc) {
    const auto raw = impl_->samplers.create(SamplerRecord{desc});
    return SamplerHandle{raw.index, raw.generation};
}

void Device::destroy_sampler(SamplerHandle h) {
    (void)impl_->samplers.destroy(core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(SamplerHandle h) const noexcept {
    return impl_->samplers.alive(core::PoolArena<SamplerRecord>::HandleType{h.index, h.generation});
}

u32 Device::bind_texture_bindless(TextureHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

u32 Device::bind_buffer_bindless(BufferHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

usize Device::bindless_slot_count() const noexcept {
    return impl_->bindless_table.size();
}

bool Device::claim_window(void* /*sdl_window*/) {
    return impl_ != nullptr;
}

void Device::release_window(void* /*sdl_window*/) {
    (void)impl_;
}

bool Device::supports_swapchain_composition(void* /*sdl_window*/, SwapchainComposition composition) const noexcept {
    return impl_ != nullptr && composition == SwapchainComposition::SDR;
}

bool Device::configure_swapchain(void* /*sdl_window*/, SwapchainComposition preferred, PresentMode present) {
    (void)preferred;
    (void)present;
    return impl_ != nullptr;
}

SwapchainComposition Device::swapchain_composition(void* /*sdl_window*/) const noexcept {
    (void)impl_;
    return SwapchainComposition::SDR;
}

TextureFormat Device::swapchain_format(void* /*sdl_window*/) const noexcept {
    return TextureFormat::RGBA8Unorm;
}

bool Device::acquire_swapchain_texture(CommandListHandle /*cmd*/, void* /*sdl_window*/, TextureHandle& out_tex,
                                       u32& out_w, u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    return false;
}

CommandListHandle Device::begin_command_list() {
    CommandListRecord rec{};
    rec.stats.frame_hash = core::fnv1a64_offset_basis;
    const auto raw = impl_->cmd_lists.create(rec);
    return CommandListHandle{raw.index, raw.generation};
}

void Device::cmd_barrier(CommandListHandle cmd, const Barrier& barrier) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (auto* tex = impl_->textures.get(
            core::PoolArena<TextureRecord>::HandleType{barrier.texture.index, barrier.texture.generation})) {
        tex->state = barrier.after;
    }
    ++cl->stats.barrier_count;
    fnv_mix_u64(cl->stats.frame_hash, 0xB1u);
    fnv_mix_u64(cl->stats.frame_hash, static_cast<u64>(barrier.before));
    fnv_mix_u64(cl->stats.frame_hash, static_cast<u64>(barrier.after));
}

void Device::cmd_begin_pass(CommandListHandle cmd, const RenderPassDesc& desc) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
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
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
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
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !detail::valid_scissor_rect(scissor)) return false;
    if (impl_->has_gl) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(scissor.x, scissor.y, static_cast<GLsizei>(scissor.width), static_cast<GLsizei>(scissor.height));
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x5C15u);
    fnv_mix_u64(cl->stats.frame_hash,
                (static_cast<u64>(static_cast<u32>(scissor.x)) << 32u) | static_cast<u64>(static_cast<u32>(scissor.y)));
    fnv_mix_u64(cl->stats.frame_hash, (static_cast<u64>(scissor.width) << 32u) | static_cast<u64>(scissor.height));
    return true;
}

void Device::cmd_bind_pipeline(CommandListHandle cmd, PipelineHandle pso) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    if (const auto* rec =
            impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation})) {
        fnv_mix_u64(cl->stats.frame_hash, rec->cache_key);
    }
}

void Device::cmd_bind_vertex_buffer(CommandListHandle cmd, BufferHandle buf, u32 slot, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    const auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{buf.index, buf.generation});
    if (rec == nullptr || rec->desc.usage != BufferUsage::Vertex || offset >= rec->desc.size) {
        if (slot == 0u) {
            cl->bound_vb = {};
            cl->bound_vb_offset = 0u;
        }
        return;
    }
    fnv_mix_u64(cl->stats.frame_hash, buf.packed() ^ (u64{slot} << 32u) ^ u64{offset});
    if (slot == 0u) {
        cl->bound_vb = buf;
        cl->bound_vb_offset = offset;
    }
}

bool Device::cmd_bind_index_buffer(CommandListHandle cmd, BufferHandle buf, IndexFormat format, u32 offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return false;
    const auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{buf.index, buf.generation});
    if (rec == nullptr || !detail::valid_index_binding(rec->desc, format, offset)) {
        cl->bound_ib = {};
        cl->bound_ib_offset = 0u;
        return false;
    }
    cl->bound_ib = buf;
    cl->bound_ib_format = format;
    cl->bound_ib_offset = offset;
    fnv_mix_u64(cl->stats.frame_hash, 0x1D3Cu ^ buf.packed() ^ (static_cast<u64>(format) << 40u) ^ u64{offset});
    return true;
}

bool Device::cmd_push_vertex_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || data.empty() || slot >= caps.max_vertex_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x7655u ^ (u64{slot} << 32u) ^ core::fnv1a64(data));
    return true;
}

bool Device::cmd_push_fragment_uniform(CommandListHandle cmd, u32 slot, ByteSpan data) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    const DeviceCapabilities caps = capabilities();
    if (cl == nullptr || data.empty() || slot >= caps.max_fragment_uniform_slots ||
        data.size() > caps.max_uniform_slot_bytes) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, 0x6655u ^ (u64{slot} << 32u) ^ core::fnv1a64(data));
    return true;
}

bool Device::cmd_bind_fragment_sampler(CommandListHandle cmd, TextureHandle texture, SamplerHandle sampler, u32 slot) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || slot >= kMaxFragmentSamplers || !valid(texture) || !valid(sampler)) {
        return false;
    }
    fnv_mix_u64(cl->stats.frame_hash, texture.packed());
    fnv_mix_u64(cl->stats.frame_hash, sampler.packed());
    fnv_mix_u64(cl->stats.frame_hash, slot);
    return true;
}

void Device::cmd_draw(CommandListHandle cmd, u32 vertex_count, u32 instance_count) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    fnv_mix_u64(cl->stats.frame_hash, (u64{vertex_count} << 32u) | u64{instance_count});
}

bool Device::cmd_draw_indexed(CommandListHandle cmd, u32 index_count, u32 instance_count, u32 first_index,
                              i32 vertex_offset) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || index_count == 0u || instance_count == 0u) return false;
    const auto* pso = impl_->pipelines.get(
        core::PoolArena<PipelineRecord>::HandleType{cl->bound_pipeline.index, cl->bound_pipeline.generation});
    const auto* vb =
        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{cl->bound_vb.index, cl->bound_vb.generation});
    const auto* ib =
        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{cl->bound_ib.index, cl->bound_ib.generation});
    if (!pso || !vb || !ib) return false;
    const auto range = detail::indexed_range(vb->desc, pso->vertex_stride, cl->bound_vb_offset, vertex_offset, ib->desc,
                                             cl->bound_ib_format, cl->bound_ib_offset, first_index, index_count);
    if (!range) return false;
    detail::record_indexed_draw(cl->stats, index_count, instance_count, first_index, vertex_offset);
    return true;
}

void Device::cmd_dispatch(CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    fnv_mix_u64(cl->stats.frame_hash, u64{group_x} ^ (u64{group_y} << 21u) ^ (u64{group_z} << 42u));
}

void Device::cmd_end_pass(CommandListHandle cmd) {
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = false;
}

FrameStats Device::submit(CommandListHandle cmd) {
    const auto h = core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation};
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

bool Device::load_pso_cache(const PsoCacheEntry& entry) {
    if (entry.key_hash == 0 || entry.blob.empty()) return false;
    impl_->pso_cache[entry.key_hash] = entry.blob;
    return true;
}

Opt<PsoCacheEntry> Device::export_pso_cache(PipelineHandle pso) const {
    const auto* rec = impl_->pipelines.get(core::PoolArena<PipelineRecord>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

} // namespace rhi
