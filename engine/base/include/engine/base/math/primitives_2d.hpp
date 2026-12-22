#pragma once

// Zero-prefix 2D geometric primitives built on top of GLM vectors.

#include <engine/base/math/scalar.hpp>
#include <engine/base/math/vector.hpp>
#include <engine/base/quad_geometry.hpp>

#include <algorithm>
#include <array>

inline constexpr f32 kBoundsHalf = 0.5f;
inline constexpr f32 kBoundsDouble = 2.0f;
inline constexpr f32 kTriangleCentroidScale = 1.0f / 3.0f;

struct Rect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;

    constexpr bool operator==(const Rect&) const noexcept = default;

    [[nodiscard]] constexpr bool empty() const noexcept { return !(w > 0.0f) || !(h > 0.0f); }
    [[nodiscard]] constexpr f32 right() const noexcept { return x + w; }
    [[nodiscard]] constexpr f32 bottom() const noexcept { return y + h; }
    [[nodiscard]] constexpr Vec2 center() const noexcept { return Vec2{x + w * kBoundsHalf, y + h * kBoundsHalf}; }

    [[nodiscard]] constexpr bool contains(Vec2 p) const noexcept {
        return !empty() && p.x >= x && p.x <= right() && p.y >= y && p.y <= bottom();
    }

    [[nodiscard]] constexpr bool intersects(const Rect& o) const noexcept {
        return !empty() && !o.empty() && x < o.right() && right() > o.x && y < o.bottom() && bottom() > o.y;
    }

    [[nodiscard]] constexpr Rect intersection(const Rect& o) const noexcept {
        if (!intersects(o)) return Rect{};
        const f32 nx = std::max(x, o.x);
        const f32 ny = std::max(y, o.y);
        const f32 nr = std::min(right(), o.right());
        const f32 nb = std::min(bottom(), o.bottom());
        return Rect{nx, ny, nr - nx, nb - ny};
    }

    [[nodiscard]] constexpr Rect union_with(const Rect& o) const noexcept {
        if (empty()) return o;
        if (o.empty()) return *this;
        const f32 nx = std::min(x, o.x);
        const f32 ny = std::min(y, o.y);
        const f32 nr = std::max(right(), o.right());
        const f32 nb = std::max(bottom(), o.bottom());
        return Rect{nx, ny, nr - nx, nb - ny};
    }

    [[nodiscard]] constexpr Rect inset(f32 amount) const noexcept {
        if (empty()) return Rect{x, y, 0.0f, 0.0f};
        const f32 nw = std::max(0.0f, w - kBoundsDouble * amount);
        const f32 nh = std::max(0.0f, h - kBoundsDouble * amount);
        return Rect{x + (w - nw) * kBoundsHalf, y + (h - nh) * kBoundsHalf, nw, nh};
    }
};

struct Segment2D {
    Vec2 a{};
    Vec2 b{};

    constexpr bool operator==(const Segment2D&) const noexcept = default;
    [[nodiscard]] constexpr f32 length_sq() const noexcept { return math::distance_sq(a, b); }
    [[nodiscard]] inline f32 length() const noexcept { return math::distance(a, b); }
    [[nodiscard]] constexpr Vec2 at(f32 t) const noexcept { return math::lerp(a, b, t); }
    [[nodiscard]] constexpr Vec2 closest_point(Vec2 p) const noexcept {
        const Vec2 ab = b - a;
        const f32 denom = math::dot(ab, ab);
        if (!(denom > 0.0f)) return a;
        return a + ab * math::saturate(math::dot(p - a, ab) / denom);
    }
};

struct Triangle2D {
    Vec2 a{};
    Vec2 b{};
    Vec2 c{};

    constexpr bool operator==(const Triangle2D&) const noexcept = default;
    [[nodiscard]] constexpr f32 signed_area() const noexcept {
        return kBoundsHalf * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    }
    [[nodiscard]] constexpr f32 area() const noexcept {
        const f32 s = signed_area();
        return s < 0.0f ? -s : s;
    }
    [[nodiscard]] constexpr Vec2 centroid() const noexcept { return (a + b + c) * kTriangleCentroidScale; }
};

struct Quad2D {
    std::array<Vec2, kQuadVertexCount> vertices{};

    constexpr bool operator==(const Quad2D&) const noexcept = default;
    [[nodiscard]] constexpr std::array<Triangle2D, 2>
    to_triangles(QuadOrder order = QuadOrder::LoopCCW) const noexcept {
        const auto idx = quad_triangle_indices(order);
        return {{
            Triangle2D{vertices[idx[0]], vertices[idx[1]], vertices[idx[2]]},
            Triangle2D{vertices[idx[3]], vertices[idx[4]], vertices[idx[5]]},
        }};
    }
};

namespace core {

using ::kBoundsDouble;
using ::kBoundsHalf;
using ::kTriangleCentroidScale;
using ::Quad2D;
using ::Rect;
using ::Segment2D;
using ::Triangle2D;

} // namespace core
