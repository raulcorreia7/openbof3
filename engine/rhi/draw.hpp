#pragma once

#include <engine/core/checked.hpp>
#include <engine/core/hash.hpp>
#include <engine/rhi/rhi.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <limits>
#include <optional>
#include <utility>

namespace rhi::internal {

#if defined(NDEBUG)
inline constexpr bool kDefaultSdlGpuTrackFrameHash = false;
#else
inline constexpr bool kDefaultSdlGpuTrackFrameHash = true;
#endif

inline constexpr u64 kIndexedDrawHashTag = 0xD1Du;
inline constexpr u64 kBarrierHashTag = 0xB1u;
inline constexpr u64 kIndexBindHashTag = 0x1D3Cu;
inline constexpr u64 kComputePassHashTag = 0xC09Fu;
inline constexpr u64 kComputeSamplerHashTag = 0xC5A9u;
inline constexpr u64 kComputeUniformHashTag = 0xC055u;
inline constexpr u64 kIndirectDispatchHashTag = 0x1D15u;
inline constexpr u64 kAsyncSyncHashTag = 0xA57Cu;
inline constexpr u32 kHighWordShiftBits = 32u;
inline constexpr u32 kIndexFormatShiftBits = 40u;
inline constexpr f32 kMinSamplerAnisotropy = 1.0f;
inline constexpr f32 kMaxSamplerAnisotropy = 16.0f;
inline constexpr u32 kDispatchGroupYShiftBits = 21u;
inline constexpr u32 kDispatchGroupZShiftBits = 42u;
inline constexpr u32 kIndirectDispatchAlignBytes = 4u;
inline constexpr u32 kRgbaBytesPerPixel = 4u;
inline constexpr u32 kR8BytesPerPixel = 1u;

[[nodiscard]] constexpr bool ValidTextureMipLevels(const TextureDesc& desc) noexcept {
    return desc.mip_levels <= 1u ||
           (desc.sample_count == 1u &&
            std::cmp_less_equal(desc.mip_levels, std::bit_width(std::max(desc.width, desc.height))));
}

[[nodiscard]] constexpr bool ValidTextureRegion(const TextureDesc& desc, const TextureRegionUpload& region,
                                                u32 bytes_per_pixel, usize byte_len) noexcept {
    if (region.width == 0u || region.height == 0u || bytes_per_pixel == 0u) return false;
    if (region.mip_level >= std::max(1u, desc.mip_levels) || !ValidTextureMipLevels(desc)) return false;
    const u32 width = std::max(1u, desc.width >> region.mip_level);
    const u32 height = std::max(1u, desc.height >> region.mip_level);
    const auto end_x = core::CheckedAdd(region.dst_x, region.width);
    const auto end_y = core::CheckedAdd(region.dst_y, region.height);
    if (!end_x || !end_y || *end_x > width || *end_y > height) return false;
    const auto pixels = core::CheckedMul(u64{region.width}, u64{region.height});
    if (!pixels) return false;
    const auto expected = core::CheckedMul(*pixels, u64{bytes_per_pixel});
    if (!expected || *expected > std::numeric_limits<u32>::max()) return false;
    return byte_len == static_cast<usize>(*expected);
}

[[nodiscard]] constexpr SamplerDesc ResolveSamplerDesc(const SamplerDesc& desc, bool supports_anisotropy) noexcept {
    SamplerDesc resolved = desc;
    if (!supports_anisotropy || !desc.enable_anisotropy) {
        resolved.enable_anisotropy = false;
        resolved.max_anisotropy = kMinSamplerAnisotropy;
        return resolved;
    }
    f32 clamped = desc.max_anisotropy;
    if (!(clamped >= kMinSamplerAnisotropy)) {
        clamped = kMinSamplerAnisotropy;
    } else if (clamped > kMaxSamplerAnisotropy) {
        clamped = kMaxSamplerAnisotropy;
    }
    resolved.enable_anisotropy = true;
    resolved.max_anisotropy = clamped;
    return resolved;
}

[[nodiscard]] constexpr bool ValidIndirectDispatchBuffer(const BufferDesc& buffer, u32 offset) noexcept {
    if (buffer.usage != BufferUsage::Indirect) return false;
    if ((offset % kIndirectDispatchAlignBytes) != 0u) return false;
    return u64{offset} + sizeof(IndirectDispatchCommand) <= buffer.size;
}

constexpr void FnvMixU64(u64& h, u64 value) noexcept {
    h = core::Fnv1a64MixU64(h, value);
}

// Fast non-cryptographic content-dedup hash (wyhash-descended, portable 64-bit).
// Do not use for persisted digests; keep core::Fnv1a64 for stable cross-version hashes.
[[nodiscard]] inline u64 ContentHash64(ByteSpan bytes) noexcept {
    if (bytes.empty()) return 0u;
    return ankerl::unordered_dense::detail::hash_bytes(bytes.data(), bytes.size());
}

[[nodiscard]] constexpr u64 ComputePipelineShaderHash(const ComputePipelineDesc& desc) noexcept {
    u64 h = core::Fnv1a64(desc.spirv);
    FnvMixU64(h, core::HashStr64(desc.entry));
    FnvMixU64(h, desc.threadcount_x);
    FnvMixU64(h, desc.threadcount_y);
    FnvMixU64(h, desc.threadcount_z);
    FnvMixU64(h, desc.num_samplers);
    FnvMixU64(h, desc.num_readonly_storage_textures);
    FnvMixU64(h, desc.num_readonly_storage_buffers);
    FnvMixU64(h, desc.num_readwrite_storage_textures);
    FnvMixU64(h, desc.num_readwrite_storage_buffers);
    FnvMixU64(h, desc.num_uniform_buffers);
    return h;
}

inline constexpr u32 kGraphicsSampleCount1 = 1u;
inline constexpr u32 kGraphicsSampleCount4 = 4u;

[[nodiscard]] constexpr bool ValidGraphicsSampleCount(u32 sample_count, bool supports_msaa_4x) noexcept {
    return sample_count == kGraphicsSampleCount1 || (sample_count == kGraphicsSampleCount4 && supports_msaa_4x);
}

[[nodiscard]] constexpr bool BindsDepthFormatAsColor(const GraphicsPipelineDesc& desc) noexcept {
    if (desc.color_targets.empty()) return IsDepthTextureFormat(desc.color_format);
    return std::ranges::any_of(desc.color_targets,
                               [](const ColorTargetDesc& ct) { return IsDepthTextureFormat(ct.format); });
}

// Target layout contract shared by every backend: depth-only pipelines bind one depth target and no
// color, and color pipelines never bind a depth format as a color target.
[[nodiscard]] constexpr bool ValidGraphicsPipelineTargets(const GraphicsPipelineDesc& desc,
                                                          bool supports_msaa_4x) noexcept {
    if (desc.color_targets.size() > kMaxColorTargets) return false;
    if (!ValidGraphicsSampleCount(desc.sample_count, supports_msaa_4x)) return false;
    if (desc.depth_only) return desc.has_depth_target && desc.color_targets.empty();
    return !BindsDepthFormatAsColor(desc);
}

[[nodiscard]] constexpr bool ValidScissorRect(const ScissorRect& rect) noexcept {
    // All backends accept the same viewport coordinates, including an empty clip.
    return std::in_range<u16>(rect.x) && std::in_range<u16>(rect.y) && std::in_range<u16>(rect.width) &&
           std::in_range<u16>(rect.height);
}

[[nodiscard]] constexpr bool ValidIndexBinding(const BufferDesc& buffer, IndexFormat format, u32 offset) noexcept {
    if (buffer.usage != BufferUsage::Index || offset >= buffer.size) return false;
    switch (format) {
    case IndexFormat::Uint16:
        return buffer.stride == sizeof(u16) && offset % sizeof(u16) == 0;
    case IndexFormat::Uint32:
        return buffer.stride == sizeof(u32) && offset % sizeof(u32) == 0;
    }
    return false;
}

struct IndexedRange {
    u32 first_index;
    u32 first_vertex;
    u32 available_vertices;
};

// Validate the binding ranges without reading index data back from the GPU.
// The caller owns the index values, including their sum with a signed base.
[[nodiscard]] inline std::optional<IndexedRange> ComputeIndexedRange(const BufferDesc& vertices, u32 stride,
                                                                     u32 vertex_bytes, i32 base,
                                                                     const BufferDesc& indices, IndexFormat format,
                                                                     u32 index_bytes, u32 first, u32 count) noexcept {
    if (vertices.usage != BufferUsage::Vertex || !ValidIndexBinding(indices, format, index_bytes)) return {};
    if (!stride) stride = vertices.stride;
    if (!stride || vertex_bytes % stride != 0u) return {};

    const u64 start = u64{first} + index_bytes / indices.stride;
    const u64 total = vertices.size / stride;
    const u64 vertex = u64{vertex_bytes / stride} + (base > 0 ? static_cast<u32>(base) : 0u);
    constexpr u32 kLimit = std::numeric_limits<u32>::max();
    if (start > kLimit || start + count > indices.size / indices.stride || vertex >= total || total > kLimit) return {};
    return IndexedRange{static_cast<u32>(start), static_cast<u32>(vertex), static_cast<u32>(total - vertex)};
}

inline void RecordIndexedDraw(FrameStats& stats, u32 count, u32 instances, u32 first, i32 base,
                              bool track_hash = true) noexcept {
    ++stats.draw_calls;
    if (!track_hash) return;
    FnvMixU64(stats.frame_hash, kIndexedDrawHashTag ^ ((u64{count} << kHighWordShiftBits) | instances));
    FnvMixU64(stats.frame_hash, (u64{first} << kHighWordShiftBits) | static_cast<u32>(base));
}

template <class CommandListT> inline void ClearIndexBinding(CommandListT& cl) noexcept {
    cl.bound_ib = {};
    cl.bound_ib_offset = 0u;
}

template <class CommandListT, class TexturePoolT>
inline void ValidateAndRecordBarrier(CommandListT* cl, TexturePoolT& textures, const Barrier& barrier,
                                     bool track_hash = true) noexcept {
    if (cl == nullptr) return;
    using TexHandle = typename TexturePoolT::HandleType;
    if (auto* tex = textures.get(TexHandle{barrier.texture.index, barrier.texture.generation})) {
        tex->state = barrier.after;
    }
    ++cl->stats.barrier_count;
    if (!track_hash) return;
    FnvMixU64(cl->stats.frame_hash, kBarrierHashTag);
    FnvMixU64(cl->stats.frame_hash, static_cast<u64>(barrier.before));
    FnvMixU64(cl->stats.frame_hash, static_cast<u64>(barrier.after));
}

template <class CommandListT, class BufferPoolT>
[[nodiscard]] inline auto ValidateBindVertexBuffer(CommandListT* cl, BufferPoolT& buffers, BufferHandle buf, u32 slot,
                                                   u32 offset, bool track_hash = true) noexcept
    -> decltype(buffers.get(typename BufferPoolT::HandleType{})) {
    if (cl == nullptr || !cl->in_pass) return nullptr;
    using BufHandle = typename BufferPoolT::HandleType;
    auto* rec = buffers.get(BufHandle{buf.index, buf.generation});
    if (rec == nullptr || rec->desc.usage != BufferUsage::Vertex || offset >= rec->desc.size) {
        if (slot == 0u) {
            cl->bound_vb = {};
            cl->bound_vb_offset = 0u;
        }
        return nullptr;
    }
    if (track_hash) {
        FnvMixU64(cl->stats.frame_hash, buf.Packed() ^ (u64{slot} << kHighWordShiftBits) ^ u64{offset});
    }
    if (slot == 0u) {
        cl->bound_vb = buf;
        cl->bound_vb_offset = offset;
    }
    return rec;
}

template <class CommandListT, class BufferPoolT, class ExtraCheck>
[[nodiscard]] inline auto ValidateBindIndexBuffer(CommandListT* cl, BufferPoolT& buffers, BufferHandle buf,
                                                  IndexFormat format, u32 offset, ExtraCheck&& extra_valid,
                                                  bool track_hash = true) noexcept
    -> decltype(buffers.get(typename BufferPoolT::HandleType{})) {
    if (cl == nullptr || !cl->in_pass) return nullptr;
    using BufHandle = typename BufferPoolT::HandleType;
    auto* rec = buffers.get(BufHandle{buf.index, buf.generation});
    if (rec == nullptr || !extra_valid(*rec) || !ValidIndexBinding(rec->desc, format, offset)) {
        ClearIndexBinding(*cl);
        return nullptr;
    }
    cl->bound_ib = buf;
    cl->bound_ib_format = format;
    cl->bound_ib_offset = offset;
    if (track_hash) {
        FnvMixU64(cl->stats.frame_hash,
                  kIndexBindHashTag ^ buf.Packed() ^ (static_cast<u64>(format) << kIndexFormatShiftBits) ^ u64{offset});
    }
    return rec;
}

template <class CommandListT, class PipelinePoolT, class BufferPoolT, class DrawFn>
[[nodiscard]] inline bool ValidateAndRecordIndexedDraw(CommandListT* cl, PipelinePoolT& pipelines, BufferPoolT& buffers,
                                                       u32 index_count, u32 instance_count, u32 first_index,
                                                       i32 vertex_offset, DrawFn&& draw_fn, bool track_hash = true) {
    if (cl == nullptr || !cl->in_pass || index_count == 0u || instance_count == 0u) return false;
    using PipeHandle = typename PipelinePoolT::HandleType;
    using BufHandle = typename BufferPoolT::HandleType;
    const auto* pso = pipelines.get(PipeHandle{cl->bound_pipeline.index, cl->bound_pipeline.generation});
    const auto* vb = buffers.get(BufHandle{cl->bound_vb.index, cl->bound_vb.generation});
    const auto* ib = buffers.get(BufHandle{cl->bound_ib.index, cl->bound_ib.generation});
    if (!pso || !vb || !ib) return false;
    const auto range = ComputeIndexedRange(vb->desc, pso->vertex_stride, cl->bound_vb_offset, vertex_offset, ib->desc,
                                           cl->bound_ib_format, cl->bound_ib_offset, first_index, index_count);
    if (!range) return false;
    if (!draw_fn(*pso, *vb, *ib, *range)) return false;
    RecordIndexedDraw(cl->stats, index_count, instance_count, first_index, vertex_offset, track_hash);
    return true;
}

} // namespace rhi::internal
