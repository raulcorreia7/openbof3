#pragma once

#include <engine/core/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include "../draw.hpp"
#include "../resource_pool.hpp"

#include <ankerl/unordered_dense.h>
#include <bit>
#include <cstring>
#include <vector>

namespace rhi::internal {

inline constexpr u32 kSoftwareMaxFragmentSamplers = 8u;
inline constexpr u32 kSoftwareMaxUniformSlots = 4u;
inline constexpr u32 kSoftwareMaxUniformBytes = 64u;
inline constexpr u32 kIndexStride16Bytes = 2u;
inline constexpr u32 kIndexStride32Bytes = 4u;
inline constexpr u64 kVertexUniformTag = 0x7655u;
inline constexpr u64 kFragmentUniformTag = 0x6655u;
inline constexpr u64 kScissorTag = 0x5C15u;

struct BufferRecord {
    BufferDesc desc;
    u32 gl_id = 0u;
    std::vector<byte> data;
    u64 content_hash = 0u;
    bool has_content = false;
};

struct TextureRecord {
    TextureDesc desc;
    u32 gl_id = 0u;
    ResourceState state = ResourceState::Undefined;
    std::vector<byte> pixels;
    u64 content_hash = 0u;
    bool has_content = false;
};

struct PipelineRecord {
    PipelineDesc desc;
    u64 cache_key = 0u;
    std::vector<byte> cache_blob;
    u32 vertex_stride = 0u;
    u32 instance_stride = 0u;
    bool enable_blend = false;
    BlendState blend_state = BlendState::Alpha;
    std::vector<VertexAttributeDesc> vertex_attributes;
    bool is_compute = false;
};

struct SamplerRecord {
    SamplerDesc desc;
};

struct CommandListRecord {
    bool in_pass = false;
    bool in_compute_pass = false;
    QueueKind queue = QueueKind::Graphics;
    QueueKind compute_queue = QueueKind::Graphics;
    bool async_work_pending = false;
    PipelineHandle bound_pipeline{};
    PipelineHandle bound_compute_pipeline{};
    BufferHandle bound_vb{};
    u32 bound_vb_offset = 0u;
    BufferHandle bound_instance_vb{};
    u32 bound_instance_vb_offset = 0u;
    BufferHandle bound_ib{};
    IndexFormat bound_ib_format = IndexFormat::Uint32;
    u32 bound_ib_offset = 0u;
    FrameStats stats{};
};

struct NoOpCallback {
    template <class... Args> constexpr void operator()(Args&&...) const noexcept {}
};

template <class ImplT, class PoolT, class HandleT>
[[nodiscard]] inline bool SoftwareHandleValid(const PoolT& pool, HandleT h) noexcept {
    return pool.Alive(typename PoolT::HandleType{h.index, h.generation});
}

template <class PoolT, class HandleT> inline void SoftwareDestroyHandle(PoolT& pool, HandleT h) {
    (void)pool.destroy(typename PoolT::HandleType{h.index, h.generation});
}

template <class ImplT, class HandleT> [[nodiscard]] inline u32 SoftwareBindBindless(ImplT& impl, HandleT h) {
    const u32 slot = static_cast<u32>(impl.bindless_table.size());
    impl.bindless_table.push_back(h.Packed());
    return slot;
}

[[nodiscard]] constexpr u64 SoftwareComputePsoKey(const PipelineDesc& desc, RHIBackendKind backend_kind) noexcept {
    u64 h = core::kFnv1a64OffsetBasis;
    FnvMixU64(h, desc.shader_id.hash);
    FnvMixU64(h, desc.shader_hash);
    FnvMixU64(h, static_cast<u64>(backend_kind));
    return h;
}

template <class PipelineRecordT, class ImplT>
[[nodiscard]] inline PipelineHandle SoftwareCreatePipeline(ImplT& impl, const PipelineDesc& desc,
                                                           RHIBackendKind backend_kind) {
    const u64 key = SoftwareComputePsoKey(desc, backend_kind);
    std::vector<byte> blob;
    if (const auto it = impl.pso_cache.find(key); it != impl.pso_cache.end()) {
        blob = it->second;
    } else {
        constexpr usize kBitsPerByte = 8u;
        constexpr u64 kLowByteMask = 0xFFu;
        blob.resize(sizeof(u64));
        for (usize i = 0; i < sizeof(u64); ++i) {
            blob[i] = static_cast<byte>((key >> (i * kBitsPerByte)) & kLowByteMask);
        }
        impl.pso_cache.emplace(key, blob);
    }
    PipelineRecordT rec{};
    rec.desc = desc;
    rec.cache_key = key;
    rec.cache_blob = std::move(blob);
    const auto raw = impl.pipelines.Create(std::move(rec));
    return PipelineHandle{raw.index, raw.generation};
}

template <class PipelineRecordT, class ImplT>
[[nodiscard]] inline PipelineHandle SoftwareCreateGraphicsPipeline(ImplT& impl, const GraphicsPipelineDesc& desc,
                                                                   RHIBackendKind backend_kind) {
    const DeviceCapabilities& caps = impl.cached_caps;
    if (desc.num_fragment_samplers > caps.max_fragment_samplers ||
        desc.num_vertex_uniform_buffers > caps.max_vertex_uniform_slots ||
        desc.num_fragment_uniform_buffers > caps.max_fragment_uniform_slots) {
        return {};
    }
    PipelineDesc pd{};
    pd.shader_id = core::StrID{desc.debug_name.empty() ? "graphics" : desc.debug_name};
    pd.shader_hash = core::Fnv1a64(desc.vertex_spirv);
    FnvMixU64(pd.shader_hash, desc.enable_blend ? (static_cast<u64>(desc.blend_state) + 1u) : 0u);
    FnvMixU64(pd.shader_hash, desc.instance_stride);
    pd.debug_name = desc.debug_name;
    const PipelineHandle h = SoftwareCreatePipeline<PipelineRecordT>(impl, pd, backend_kind);
    if (auto* rec = impl.pipelines.get(typename ResourcePool<PipelineRecordT>::HandleType{h.index, h.generation})) {
        rec->vertex_stride = desc.vertex_stride;
        if constexpr (requires { rec->instance_stride; }) {
            rec->instance_stride = desc.instance_stride;
            rec->enable_blend = desc.enable_blend;
            rec->blend_state = desc.blend_state;
            rec->vertex_attributes.assign(desc.vertex_attributes.begin(), desc.vertex_attributes.end());
        }
    }
    return h;
}

template <class PipelineRecordT, class ImplT>
[[nodiscard]] inline PipelineHandle SoftwareCreateComputePipeline(ImplT& impl, const ComputePipelineDesc& desc,
                                                                  RHIBackendKind backend_kind) {
    PipelineDesc pd{};
    pd.shader_id = core::StrID{desc.debug_name.empty() ? "compute" : desc.debug_name};
    pd.shader_hash = ComputePipelineShaderHash(desc);
    pd.debug_name = desc.debug_name;
    const PipelineHandle h = SoftwareCreatePipeline<PipelineRecordT>(impl, pd, backend_kind);
    if (auto* rec = impl.pipelines.get(typename ResourcePool<PipelineRecordT>::HandleType{h.index, h.generation})) {
        rec->is_compute = true;
    }
    return h;
}

template <class ImplT> [[nodiscard]] inline bool SoftwareLoadPsoCache(ImplT& impl, const PsoCacheEntry& entry) {
    if (entry.key_hash == 0u || entry.blob.empty()) return false;
    impl.pso_cache[entry.key_hash] = entry.blob;
    return true;
}

template <class PipelineRecordT, class ImplT>
[[nodiscard]] inline Opt<PsoCacheEntry> SoftwareExportPsoCache(const ImplT& impl, PipelineHandle pso) {
    const auto* rec = impl.pipelines.get(typename ResourcePool<PipelineRecordT>::HandleType{pso.index, pso.generation});
    if (rec == nullptr) return std::nullopt;
    return PsoCacheEntry{rec->cache_key, rec->cache_blob};
}

template <class BufferRecordT, class ImplT, class OnCreate = NoOpCallback>
[[nodiscard]] inline BufferHandle SoftwareCreateBuffer(ImplT& impl, const BufferDesc& desc, OnCreate&& on_create = {}) {
    if (desc.size == 0u) return {};
    if (desc.usage == BufferUsage::Index &&
        ((desc.stride != kIndexStride16Bytes && desc.stride != kIndexStride32Bytes) ||
         (desc.size % desc.stride) != 0u)) {
        return {};
    }
    BufferRecordT rec{};
    rec.desc = desc;
    on_create(rec);
    const auto raw = impl.buffers.Create(std::move(rec));
    return BufferHandle{raw.index, raw.generation};
}

template <class BufferRecordT, class ImplT, class OnUpload = NoOpCallback>
[[nodiscard]] inline bool SoftwareUploadBuffer(ImplT& impl, BufferHandle h, ByteSpan data, OnUpload&& on_upload = {}) {
    auto* rec = impl.buffers.get(typename ResourcePool<BufferRecordT>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    const u64 hash = ContentHash64(data);
    if (rec->has_content && rec->data.size() == data.size() && rec->content_hash == hash) {
        ++impl.upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->data.assign(data.begin(), data.end());
    rec->content_hash = hash;
    rec->has_content = true;
    on_upload(*rec, data);
    ++impl.upload_stats.buffer_uploads;
    impl.upload_stats.bytes_uploaded += data.size();
    impl.RecordUploadSubmit();
    return true;
}

template <class ImplT> inline void SoftwareBeginUploadBatch(ImplT& impl) noexcept {
    impl.upload_batch_active = true;
    impl.batch_pending_ops = 0u;
}

template <class ImplT> [[nodiscard]] inline bool SoftwareEndUploadBatch(ImplT& impl) noexcept {
    impl.upload_batch_active = false;
    if (impl.batch_pending_ops > 0u) {
        ++impl.upload_stats.staging_submits;
        impl.batch_pending_ops = 0u;
    }
    return true;
}

template <class CommandListRecordT, class ImplT>
[[nodiscard]] inline bool SoftwareEndUploadBatch(ImplT& impl, CommandListHandle cmd) noexcept {
    const auto* cl =
        impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || cl->in_pass || cl->in_compute_pass || cl->stats.pass_count > 0u ||
        cl->stats.compute_pass_count > 0u) {
        impl.upload_batch_active = false;
        impl.batch_pending_ops = 0u;
        return false;
    }
    return SoftwareEndUploadBatch(impl);
}

template <class TextureRecordT, class ImplT, class OnCreate = NoOpCallback>
[[nodiscard]] inline TextureHandle SoftwareCreateTexture(ImplT& impl, const TextureDesc& desc,
                                                         OnCreate&& on_create = {}) {
    if (desc.width == 0u || desc.height == 0u || desc.width > kDefaultMaxTextureDim ||
        desc.height > kDefaultMaxTextureDim) {
        return {};
    }
    if (!IsDepthTextureFormat(desc.format) && desc.sampled && desc.storage_read) {
        return {};
    }
    TextureRecordT rec{};
    rec.desc = desc;
    rec.state = ResourceState::Undefined;
    on_create(rec);
    const auto raw = impl.textures.Create(std::move(rec));
    return TextureHandle{raw.index, raw.generation};
}

template <class TextureRecordT, class ImplT, class OnUpload = NoOpCallback>
[[nodiscard]] inline bool SoftwareUploadPixels(ImplT& impl, TextureHandle h, TextureFormat format, ByteSpan bytes,
                                               OnUpload&& on_upload = {}) {
    auto* rec = impl.textures.get(typename ResourcePool<TextureRecordT>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bpp = format == TextureFormat::R8Unorm ? kR8BytesPerPixel : kRgbaBytesPerPixel;
    const TextureRegionUpload full{0u, 0u, rec->desc.width, rec->desc.height};
    if (!ValidTextureRegion(rec->desc, full, bpp, bytes.size())) return false;

    const u64 hash = ContentHash64(bytes);
    if (rec->has_content && rec->pixels.size() == bytes.size() && rec->content_hash == hash) {
        ++impl.upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->pixels.assign(bytes.begin(), bytes.end());
    rec->content_hash = hash;
    rec->has_content = true;
    on_upload(*rec, format, bytes);
    ++impl.upload_stats.texture_uploads;
    impl.upload_stats.bytes_uploaded += bytes.size();
    impl.RecordUploadSubmit();
    return true;
}

template <class TextureRecordT, class ImplT, class OnUpload = NoOpCallback>
[[nodiscard]] inline bool SoftwareUploadPixelRegion(ImplT& impl, TextureHandle h, TextureFormat format,
                                                    const TextureRegionUpload& region, ByteSpan bytes,
                                                    OnUpload&& on_upload = {}) {
    auto* rec = impl.textures.get(typename ResourcePool<TextureRecordT>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bpp = format == TextureFormat::R8Unorm ? kR8BytesPerPixel : kRgbaBytesPerPixel;
    if (!ValidTextureRegion(rec->desc, region, bpp, bytes.size())) return false;

    const usize total_size = static_cast<usize>(rec->desc.width) * rec->desc.height * bpp;
    if (rec->pixels.size() != total_size) {
        rec->pixels.assign(total_size, byte{0});
    }
    const usize dst_row_stride = static_cast<usize>(rec->desc.width) * bpp;
    const usize src_row_stride = static_cast<usize>(region.width) * bpp;
    for (u32 y = 0u; y < region.height; ++y) {
        const usize dst_off =
            (static_cast<usize>(region.dst_y + y) * dst_row_stride) + (static_cast<usize>(region.dst_x) * bpp);
        std::memcpy(rec->pixels.data() + dst_off, bytes.data() + (static_cast<usize>(y) * src_row_stride),
                    src_row_stride);
    }
    rec->has_content = false;
    rec->content_hash = 0u;
    on_upload(*rec, format, region, bytes);
    ++impl.upload_stats.texture_uploads;
    impl.upload_stats.bytes_uploaded += bytes.size();
    impl.RecordUploadSubmit();
    return true;
}

template <class TextureRecordT, class ImplT>
[[nodiscard]] inline bool SoftwareDownloadTextureRgba8(const ImplT& impl, TextureHandle h,
                                                       std::vector<byte>& out_rgba) {
    const auto* rec = impl.textures.get(typename ResourcePool<TextureRecordT>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != TextureFormat::RGBA8Unorm) return false;
    const usize expected = static_cast<usize>(rec->desc.width) * rec->desc.height * kRgbaBytesPerPixel;
    if (rec->pixels.size() == expected) {
        out_rgba = rec->pixels;
    } else {
        out_rgba.assign(expected, byte{0});
    }
    return true;
}

template <class SamplerRecordT, class ImplT>
[[nodiscard]] inline SamplerHandle SoftwareCreateSampler(ImplT& impl, const SamplerDesc& desc) {
    const SamplerDesc resolved = ResolveSamplerDesc(desc, impl.cached_caps.supports_anisotropy);
    const auto raw = impl.samplers.Create(SamplerRecordT{resolved});
    return SamplerHandle{raw.index, raw.generation};
}

template <class SamplerRecordT, class ImplT>
[[nodiscard]] inline Opt<SamplerDesc> SoftwareGetSamplerDesc(const ImplT& impl, SamplerHandle h) noexcept {
    const auto* rec = impl.samplers.get(typename ResourcePool<SamplerRecordT>::HandleType{h.index, h.generation});
    if (rec == nullptr) return std::nullopt;
    return rec->desc;
}

template <class CommandListRecordT>
[[nodiscard]] inline bool SoftwarePushUniform(CommandListRecordT* cl, u32 max_slots, u32 max_bytes, u64 tag, u32 slot,
                                              ByteSpan data) noexcept {
    if (cl == nullptr || data.empty() || slot >= max_slots || data.size() > max_bytes) return false;
    FnvMixU64(cl->stats.frame_hash, tag ^ (u64{slot} << kHighWordShiftBits) ^
                                        ankerl::unordered_dense::detail::hash_bytes(data.data(), data.size()));
    return true;
}

template <class CommandListRecordT, class ImplT>
[[nodiscard]] inline CommandListHandle SoftwareBeginCommandList(ImplT& impl, QueueKind queue) {
    CommandListRecordT rec{};
    rec.queue = queue;
    rec.stats.frame_hash = core::kFnv1a64OffsetBasis;
    const auto raw = impl.cmd_lists.Create(rec);
    return CommandListHandle{raw.index, raw.generation};
}

template <class CommandListRecordT, class ImplT>
inline void SoftwareEndComputePass(ImplT& impl, CommandListHandle cmd) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass) return;
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        cl->stats.async_fence_value = ++impl.async_fence_value;
        cl->async_work_pending = true;
    }
    cl->bound_compute_pipeline = {};
    cl->in_compute_pass = false;
}

template <class CommandListRecordT, class ImplT>
inline void SoftwareEndPass(ImplT& impl, CommandListHandle cmd) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->in_pass = false;
}

template <class CommandListRecordT, class ImplT, class OnBegin = NoOpCallback>
inline void SoftwareBeginPass(ImplT& impl, CommandListHandle cmd, const RenderPassDesc& desc, OnBegin&& on_begin = {}) {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    if (cl->in_compute_pass) SoftwareEndComputePass<CommandListRecordT>(impl, cmd);
    if (cl->async_work_pending) {
        ++cl->stats.async_queue_syncs;
        cl->async_work_pending = false;
        FnvMixU64(cl->stats.frame_hash, kAsyncSyncHashTag ^ cl->stats.async_fence_value);
    }
    cl->in_pass = true;
    cl->bound_pipeline = {};
    cl->bound_vb = {};
    cl->bound_vb_offset = 0u;
    if constexpr (requires { cl->bound_instance_vb; }) {
        cl->bound_instance_vb = {};
        cl->bound_instance_vb_offset = 0u;
    }
    cl->bound_ib = {};
    cl->bound_ib_offset = 0u;
    ++cl->stats.pass_count;
    FnvMixU64(cl->stats.frame_hash, core::HashStr64(desc.debug_name));
    on_begin(desc);
}

template <class CommandListRecordT, class ImplT, class OnViewport = NoOpCallback>
inline void SoftwareSetViewport(ImplT& impl, CommandListHandle cmd, const Viewport& viewport,
                                OnViewport&& on_viewport = {}) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass) return;
    on_viewport(viewport);
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.x));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.y));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.width));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.height));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.min_depth));
    FnvMixU64(cl->stats.frame_hash, std::bit_cast<u32>(viewport.max_depth));
}

template <class CommandListRecordT, class ImplT, class OnScissor = NoOpCallback>
[[nodiscard]] inline bool SoftwareSetScissor(ImplT& impl, CommandListHandle cmd, const ScissorRect& scissor,
                                             OnScissor&& on_scissor = {}) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || !ValidScissorRect(scissor)) return false;
    on_scissor(scissor);
    FnvMixU64(cl->stats.frame_hash, kScissorTag);
    FnvMixU64(cl->stats.frame_hash, (static_cast<u64>(static_cast<u32>(scissor.x)) << kHighWordShiftBits) |
                                        static_cast<u64>(static_cast<u32>(scissor.y)));
    FnvMixU64(cl->stats.frame_hash,
              (static_cast<u64>(scissor.width) << kHighWordShiftBits) | static_cast<u64>(scissor.height));
    return true;
}

template <class CommandListRecordT, class PipelineRecordT, class ImplT, class OnBind = NoOpCallback>
inline void SoftwareBindPipeline(ImplT& impl, CommandListHandle cmd, PipelineHandle pso,
                                 OnBind&& on_bind = {}) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_pipeline = pso;
    if (const auto* rec =
            impl.pipelines.get(typename ResourcePool<PipelineRecordT>::HandleType{pso.index, pso.generation})) {
        FnvMixU64(cl->stats.frame_hash, rec->cache_key);
        on_bind(*rec);
    }
}

template <class CommandListRecordT, class TextureRecordT, class SamplerRecordT, class ImplT>
[[nodiscard]] inline bool SoftwareBindFragmentSampler(const ImplT& impl, CommandListHandle cmd, TextureHandle texture,
                                                      SamplerHandle sampler, u32 slot, u32 max_samplers) noexcept {
    auto* cl = const_cast<ImplT&>(impl).cmd_lists.get(
        typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    const bool valid_tex =
        impl.textures.Alive(typename ResourcePool<TextureRecordT>::HandleType{texture.index, texture.generation});
    const bool valid_sampler =
        impl.samplers.Alive(typename ResourcePool<SamplerRecordT>::HandleType{sampler.index, sampler.generation});
    if (cl == nullptr || !cl->in_pass || slot >= max_samplers || !valid_tex || !valid_sampler) {
        return false;
    }
    FnvMixU64(cl->stats.frame_hash, texture.Packed());
    FnvMixU64(cl->stats.frame_hash, sampler.Packed());
    FnvMixU64(cl->stats.frame_hash, slot);
    return true;
}

template <class CommandListRecordT, class ImplT, class OnDraw = NoOpCallback>
inline void SoftwareDraw(ImplT& impl, CommandListHandle cmd, u32 vertex_count, u32 instance_count,
                         OnDraw&& on_draw = {}) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_pass || vertex_count == 0u || instance_count == 0u) return;
    ++cl->stats.draw_calls;
    FnvMixU64(cl->stats.frame_hash, (u64{vertex_count} << kHighWordShiftBits) | u64{instance_count});
    on_draw(vertex_count, instance_count);
}

template <class CommandListRecordT, class ImplT>
[[nodiscard]] inline bool SoftwareBeginComputePass(ImplT& impl, CommandListHandle cmd,
                                                   const ComputePassDesc& desc) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    if (cl->in_pass) SoftwareEndPass<CommandListRecordT>(impl, cmd);
    if (cl->in_compute_pass) SoftwareEndComputePass<CommandListRecordT>(impl, cmd);
    cl->in_compute_pass = true;
    cl->compute_queue = desc.queue;
    cl->bound_compute_pipeline = {};
    ++cl->stats.compute_pass_count;
    FnvMixU64(cl->stats.frame_hash, kComputePassHashTag ^ core::HashStr64(desc.debug_name));
    FnvMixU64(cl->stats.frame_hash, static_cast<u64>(desc.queue));
    return true;
}

template <class CommandListRecordT, class PipelineRecordT, class ImplT>
inline void SoftwareBindComputePipeline(ImplT& impl, CommandListHandle cmd, PipelineHandle pso) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    cl->bound_compute_pipeline = pso;
    if (const auto* rec =
            impl.pipelines.get(typename ResourcePool<PipelineRecordT>::HandleType{pso.index, pso.generation})) {
        FnvMixU64(cl->stats.frame_hash, rec->cache_key);
    }
}

template <class CommandListRecordT, class TextureRecordT, class SamplerRecordT, class ImplT>
[[nodiscard]] inline bool SoftwareBindComputeSampler(ImplT& impl, CommandListHandle cmd, TextureHandle texture,
                                                     SamplerHandle sampler, u32 slot, u32 max_samplers) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    const auto* tex =
        impl.textures.get(typename ResourcePool<TextureRecordT>::HandleType{texture.index, texture.generation});
    const bool valid_sampler =
        impl.samplers.Alive(typename ResourcePool<SamplerRecordT>::HandleType{sampler.index, sampler.generation});
    if (cl == nullptr || !cl->in_compute_pass || slot >= max_samplers || tex == nullptr || !tex->desc.sampled ||
        !valid_sampler) {
        return false;
    }
    FnvMixU64(cl->stats.frame_hash, kComputeSamplerHashTag ^ texture.Packed() ^ sampler.Packed() ^ u64{slot});
    return true;
}

template <class CommandListRecordT, class ImplT>
inline void SoftwareDispatch(ImplT& impl, CommandListHandle cmd, u32 group_x, u32 group_y, u32 group_z) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return;
    ++cl->stats.dispatch_calls;
    if (cl->in_compute_pass && cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    FnvMixU64(cl->stats.frame_hash,
              u64{group_x} ^ (u64{group_y} << kDispatchGroupYShiftBits) ^ (u64{group_z} << kDispatchGroupZShiftBits));
}

template <class CommandListRecordT, class PipelineRecordT, class BufferRecordT, class ImplT>
[[nodiscard]] inline bool SoftwareDispatchIndirect(ImplT& impl, CommandListHandle cmd, BufferHandle buffer,
                                                   u32 offset) noexcept {
    auto* cl = impl.cmd_lists.get(typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr || !cl->in_compute_pass) return false;
    const bool valid_pso = impl.pipelines.Alive(typename ResourcePool<PipelineRecordT>::HandleType{
        cl->bound_compute_pipeline.index, cl->bound_compute_pipeline.generation});
    if (!valid_pso) return false;
    const auto* buf =
        impl.buffers.get(typename ResourcePool<BufferRecordT>::HandleType{buffer.index, buffer.generation});
    if (buf == nullptr || !ValidIndirectDispatchBuffer(buf->desc, offset)) return false;
    ++cl->stats.dispatch_calls;
    ++cl->stats.indirect_dispatch_calls;
    if (cl->compute_queue == QueueKind::AsyncCompute) {
        ++cl->stats.async_compute_dispatches;
    }
    FnvMixU64(cl->stats.frame_hash, kIndirectDispatchHashTag ^ buffer.Packed() ^ u64{offset});
    return true;
}

template <class CommandListRecordT, class ImplT, class OnSubmit = NoOpCallback>
[[nodiscard]] inline FrameStats SoftwareSubmitCommandList(ImplT& impl, CommandListHandle cmd,
                                                          OnSubmit&& on_submit = {}) {
    const auto h = typename ResourcePool<CommandListRecordT>::HandleType{cmd.index, cmd.generation};
    FrameStats out{};
    if (auto* cl = impl.cmd_lists.get(h)) {
        if (cl->in_compute_pass) SoftwareEndComputePass<CommandListRecordT>(impl, cmd);
        if (cl->queue == QueueKind::AsyncCompute || cl->async_work_pending) {
            if (cl->stats.async_fence_value == 0u) {
                cl->stats.async_fence_value = ++impl.async_fence_value;
            }
            ++cl->stats.async_queue_syncs;
            cl->async_work_pending = false;
        }
        out = cl->stats;
    }
    (void)impl.cmd_lists.destroy(h);
    on_submit();
    return out;
}

struct SoftwareDeviceState {
    DeviceCapabilities cached_caps{};
    isize gl_ctx = 0;
    u32 gl_program = 0u;
    u32 gl_vao = 0u;
    bool has_gl = false;
    bool ray_queries_supported = false;
    u64 async_fence_value = 0u;

    ResourcePool<BufferRecord> buffers;
    ResourcePool<TextureRecord> textures;
    ResourcePool<PipelineRecord> pipelines;
    ResourcePool<SamplerRecord> samplers;
    ResourcePool<CommandListRecord> cmd_lists;

    std::vector<u64> bindless_table;
    ankerl::unordered_dense::map<u64, std::vector<byte>> pso_cache;
    bool upload_batch_active = false;
    u32 batch_pending_ops = 0u;
    UploadStats upload_stats{};

    void RecordUploadSubmit() noexcept {
        if (upload_batch_active) {
            ++batch_pending_ops;
        } else {
            ++upload_stats.staging_submits;
        }
    }
};

struct SoftwareBackendHooks {
    RHIBackendKind backend = RHIBackendKind::Null;
    DeviceCapabilities (*capabilities)() noexcept = nullptr;
    StrView (*driver_name)(const SoftwareDeviceState& impl) noexcept = nullptr;
    void (*init_context)(SoftwareDeviceState& impl) = nullptr;
    void (*destroy_context)(SoftwareDeviceState& impl) noexcept = nullptr;
    void (*on_create_buffer)(SoftwareDeviceState& impl, BufferRecord& rec) = nullptr;
    void (*on_destroy_buffer)(SoftwareDeviceState& impl, const BufferRecord& rec) noexcept = nullptr;
    void (*on_upload_buffer)(SoftwareDeviceState& impl, const BufferRecord& rec, ByteSpan data) = nullptr;
    void (*on_create_texture)(SoftwareDeviceState& impl, TextureRecord& rec) = nullptr;
    void (*on_destroy_texture)(SoftwareDeviceState& impl, const TextureRecord& rec) noexcept = nullptr;
    void (*on_upload_pixels)(SoftwareDeviceState& impl, const TextureRecord& rec, TextureFormat fmt,
                             ByteSpan data) = nullptr;
    void (*on_upload_pixel_region)(SoftwareDeviceState& impl, const TextureRecord& rec, TextureFormat fmt,
                                   const TextureRegionUpload& region, ByteSpan data) = nullptr;
    void (*on_begin_pass)(SoftwareDeviceState& impl, const RenderPassDesc& desc) = nullptr;
    void (*on_set_viewport)(SoftwareDeviceState& impl, const Viewport& vp) noexcept = nullptr;
    void (*on_set_scissor)(SoftwareDeviceState& impl, const ScissorRect& sc) noexcept = nullptr;
    void (*on_bind_pipeline)(SoftwareDeviceState& impl, const PipelineRecord& rec) noexcept = nullptr;
    void (*on_bind_vertex_buffer)(SoftwareDeviceState& impl, const CommandListRecord& cl, const BufferRecord& rec,
                                  u32 slot, u32 offset) noexcept = nullptr;
    void (*on_bind_index_buffer)(SoftwareDeviceState& impl, const BufferRecord& rec) noexcept = nullptr;
    void (*on_draw)(SoftwareDeviceState& impl, u32 vertex_count, u32 instance_count) noexcept = nullptr;
    void (*on_draw_indexed)(SoftwareDeviceState& impl, const CommandListRecord& cl, const BufferRecord& ib,
                            u32 index_count, u32 instance_count, u32 first_index) noexcept = nullptr;
    void (*on_submit)(SoftwareDeviceState& impl) noexcept = nullptr;
};

[[nodiscard]] const SoftwareBackendHooks& GetSoftwareBackendHooks() noexcept;

} // namespace rhi::internal

namespace rhi {

struct Device::Impl : internal::SoftwareDeviceState {};

} // namespace rhi
