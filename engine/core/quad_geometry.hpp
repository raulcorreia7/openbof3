#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <concepts>
#include <limits>

enum class QuadOrder : u8 {
    LoopCCW = 0,
    Strip = 1,
};

inline constexpr usize kQuadVertexCount = 4u;
inline constexpr usize kQuadTriangleIndexCount = 6u;
inline constexpr usize kQuadSecondTriOffset = 3u;
inline constexpr usize kFullscreenTriangleVertexCount = 3u;

[[nodiscard]] constexpr std::array<u16, kQuadTriangleIndexCount>
QuadTriangleIndices(QuadOrder order = QuadOrder::LoopCCW) noexcept {
    constexpr std::array<u16, kQuadTriangleIndexCount> kLoopCCW{0u, 1u, 2u, 0u, 2u, 3u};
    constexpr std::array<u16, kQuadTriangleIndexCount> kStrip{0u, 1u, 2u, 2u, 1u, 3u};
    return order == QuadOrder::Strip ? kStrip : kLoopCCW;
}

template <class Vertex>
[[nodiscard]] constexpr std::array<Vertex, kQuadTriangleIndexCount>
QuadToTriangles(const std::array<Vertex, kQuadVertexCount>& quad, QuadOrder order = QuadOrder::LoopCCW) noexcept {
    const auto indices = QuadTriangleIndices(order);
    return {{
        quad[indices[0]],
        quad[indices[1]],
        quad[indices[2]],
        quad[indices[kQuadSecondTriOffset + 0u]],
        quad[indices[kQuadSecondTriOffset + 1u]],
        quad[indices[kQuadSecondTriOffset + 2u]],
    }};
}

template <class Container, class Vertex>
constexpr void AppendQuadTriangles(Container& out, const std::array<Vertex, kQuadVertexCount>& quad,
                                   QuadOrder order = QuadOrder::LoopCCW) {
    const auto indices = QuadTriangleIndices(order);
    for (const u16 idx : indices) {
        out.push_back(quad[idx]);
    }
}

template <std::unsigned_integral IndexT>
constexpr usize FillQuadIndices(MutSpan<IndexT> out, usize quad_count, IndexT base_vertex = 0,
                                QuadOrder order = QuadOrder::LoopCCW) noexcept {
    if (quad_count == 0u) return 0u;
    if (quad_count > std::numeric_limits<usize>::max() / kQuadTriangleIndexCount) return 0u;
    const usize index_count = quad_count * kQuadTriangleIndexCount;
    if (out.size() < index_count) return 0u;

    const u64 max_index = static_cast<u64>(std::numeric_limits<IndexT>::max());
    const u64 base = static_cast<u64>(base_vertex);
    const u64 remaining = max_index - base;
    if (remaining < kQuadVertexCount - 1u) return 0u;
    const u64 max_quads_minus_one = (remaining - (kQuadVertexCount - 1u)) / kQuadVertexCount;
    if (static_cast<u64>(quad_count - 1u) > max_quads_minus_one) return 0u;

    const auto pattern = QuadTriangleIndices(order);
    u64 vbase = base;
    usize write = 0u;
    for (usize q = 0u; q < quad_count; ++q) {
        for (usize i = 0u; i < kQuadTriangleIndexCount; ++i) {
            out[write + i] = static_cast<IndexT>(vbase + pattern[i]);
        }
        write += kQuadTriangleIndexCount;
        if (q + 1u < quad_count) {
            vbase += kQuadVertexCount;
        }
    }
    return index_count;
}

struct FullscreenTriangleVertex {
    f32 x;
    f32 y;
    f32 u;
    f32 v;
};

[[nodiscard]] constexpr std::array<FullscreenTriangleVertex, kFullscreenTriangleVertexCount>
FullscreenTriangle() noexcept {
    return {{
        {0.0f, 0.0f, 0.0f, 0.0f},
        {2.0f, 0.0f, 2.0f, 0.0f},
        {0.0f, 2.0f, 0.0f, 2.0f},
    }};
}

namespace core {

using ::AppendQuadTriangles;
using ::FillQuadIndices;
using ::FullscreenTriangle;
using ::FullscreenTriangleVertex;
using ::kFullscreenTriangleVertexCount;
using ::kQuadSecondTriOffset;
using ::kQuadTriangleIndexCount;
using ::kQuadVertexCount;
using ::QuadOrder;
using ::QuadToTriangles;
using ::QuadTriangleIndices;

} // namespace core
