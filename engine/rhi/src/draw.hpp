#pragma once

#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include <limits>
#include <optional>

namespace engine::rhi::detail {

constexpr void fnv_mix_u64(u64& h, u64 value) noexcept {
    h = foundation::base::fnv1a64_mix_u64(h, value);
}

[[nodiscard]] constexpr bool valid_scissor_rect(const ScissorRect& rect) noexcept {
    // All backends accept the same viewport coordinates, including an empty clip.
    constexpr auto limit = std::numeric_limits<u16>::max();
    return rect.x >= 0 && rect.y >= 0 && rect.x <= limit && rect.y <= limit && rect.width <= limit &&
           rect.height <= limit;
}

[[nodiscard]] constexpr bool valid_index_binding(const BufferDesc& buffer, IndexFormat format, u32 offset) noexcept {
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
[[nodiscard]] inline std::optional<IndexedRange> indexed_range(const BufferDesc& vertices, u32 stride, u32 vertex_bytes,
                                                               i32 base, const BufferDesc& indices, IndexFormat format,
                                                               u32 index_bytes, u32 first, u32 count) noexcept {
    if (vertices.usage != BufferUsage::Vertex || !valid_index_binding(indices, format, index_bytes)) return {};
    if (!stride) stride = vertices.stride;
    if (!stride || vertex_bytes % stride != 0u) return {};

    const u64 start = u64{first} + index_bytes / indices.stride;
    const u64 total = vertices.size / stride;
    const u64 vertex = u64{vertex_bytes / stride} + (base > 0 ? static_cast<u32>(base) : 0u);
    constexpr u32 limit = std::numeric_limits<u32>::max();
    if (start > limit || start + count > indices.size / indices.stride || vertex >= total || total > limit) return {};
    return IndexedRange{static_cast<u32>(start), static_cast<u32>(vertex), static_cast<u32>(total - vertex)};
}

inline void record_indexed_draw(FrameStats& stats, u32 count, u32 instances, u32 first, i32 base) noexcept {
    ++stats.draw_calls;
    fnv_mix_u64(stats.frame_hash, 0xD1Du ^ ((u64{count} << 32u) | instances));
    fnv_mix_u64(stats.frame_hash, (u64{first} << 32u) | static_cast<u32>(base));
}

} // namespace engine::rhi::detail
