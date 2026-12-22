#pragma once

#include <engine/base/scalars.hpp>
#include <engine/base/types.hpp>

#include <array>
#include <concepts>
#include <limits>

enum class QuadOrder : u8 {
    LoopCCW = 0,
    Strip = 1,
};

inline constexpr usize kQuadVertexCount = 4u;
inline constexpr usize kQuadTriangleIndexCount = 6u;

[[nodiscard]] constexpr std::array<u16, kQuadTriangleIndexCount>
quad_triangle_indices(QuadOrder order = QuadOrder::LoopCCW) noexcept {
    constexpr std::array<u16, kQuadTriangleIndexCount> kLoopCCW{0u, 1u, 2u, 0u, 2u, 3u};
    constexpr std::array<u16, kQuadTriangleIndexCount> kStrip{0u, 1u, 2u, 2u, 1u, 3u};
    return order == QuadOrder::Strip ? kStrip : kLoopCCW;
}

template <class Vertex>
[[nodiscard]] constexpr std::array<Vertex, kQuadTriangleIndexCount>
quad_to_triangles(const std::array<Vertex, kQuadVertexCount>& quad, QuadOrder order = QuadOrder::LoopCCW) noexcept {
    const auto indices = quad_triangle_indices(order);
    return {{
        quad[indices[0]],
        quad[indices[1]],
        quad[indices[2]],
        quad[indices[3]],
        quad[indices[4]],
        quad[indices[5]],
    }};
}

template <class Container, class Vertex>
constexpr void append_quad_triangles(Container& out, const std::array<Vertex, kQuadVertexCount>& quad,
                                     QuadOrder order = QuadOrder::LoopCCW) {
    const auto indices = quad_triangle_indices(order);
    for (const u16 idx : indices) {
        out.push_back(quad[idx]);
    }
}

template <std::unsigned_integral IndexT>
constexpr usize fill_quad_indices(MutSpan<IndexT> out, usize quad_count, IndexT base_vertex = 0,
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

    const auto pattern = quad_triangle_indices(order);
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

[[nodiscard]] constexpr std::array<FullscreenTriangleVertex, 3u> fullscreen_triangle() noexcept {
    return {{
        {0.0f, 0.0f, 0.0f, 0.0f},
        {2.0f, 0.0f, 2.0f, 0.0f},
        {0.0f, 2.0f, 0.0f, 2.0f},
    }};
}

namespace core {

using ::append_quad_triangles;
using ::fill_quad_indices;
using ::fullscreen_triangle;
using ::FullscreenTriangleVertex;
using ::kQuadTriangleIndexCount;
using ::kQuadVertexCount;
using ::quad_to_triangles;
using ::quad_triangle_indices;
using ::QuadOrder;

} // namespace core
