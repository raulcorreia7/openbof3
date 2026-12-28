#pragma once

// Zero-prefix 2D geometric primitives built on top of GLM vectors.

#include <engine/core/math/scalar.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/quad_geometry.hpp>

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
    [[nodiscard]] constexpr f32 Right() const noexcept { return x + w; }
    [[nodiscard]] constexpr f32 Bottom() const noexcept { return y + h; }
    [[nodiscard]] constexpr Vec2 Center() const noexcept { return Vec2{x + w * kBoundsHalf, y + h * kBoundsHalf}; }

    [[nodiscard]] constexpr bool contains(Vec2 p) const noexcept {
        return !empty() && p.x >= x && p.x <= Right() && p.y >= y && p.y <= Bottom();
    }

    [[nodiscard]] constexpr bool Intersects(const Rect& o) const noexcept {
        return !empty() && !o.empty() && x < o.Right() && Right() > o.x && y < o.Bottom() && Bottom() > o.y;
    }

    [[nodiscard]] constexpr Rect Intersection(const Rect& o) const noexcept {
        if (!Intersects(o)) return Rect{};
        const f32 nx = std::max(x, o.x);
        const f32 ny = std::max(y, o.y);
        const f32 nr = std::min(Right(), o.Right());
        const f32 nb = std::min(Bottom(), o.Bottom());
        return Rect{nx, ny, nr - nx, nb - ny};
    }

    [[nodiscard]] constexpr Rect UnionWith(const Rect& o) const noexcept {
        if (empty()) return o;
        if (o.empty()) return *this;
        const f32 nx = std::min(x, o.x);
        const f32 ny = std::min(y, o.y);
        const f32 nr = std::max(Right(), o.Right());
        const f32 nb = std::max(Bottom(), o.Bottom());
        return Rect{nx, ny, nr - nx, nb - ny};
    }

    [[nodiscard]] constexpr Rect Inset(f32 amount) const noexcept {
        if (empty()) return Rect{x, y, 0.0f, 0.0f};
        const f32 nw = std::max(0.0f, w - kBoundsDouble * amount);
        const f32 nh = std::max(0.0f, h - kBoundsDouble * amount);
        return Rect{x + (w - nw) * kBoundsHalf, y + (h - nh) * kBoundsHalf, nw, nh};
    }
};

struct IRect {
    i32 x = 0;
    i32 y = 0;
    i32 w = 0;
    i32 h = 0;

    constexpr bool operator==(const IRect&) const noexcept = default;
    [[nodiscard]] constexpr bool empty() const noexcept { return w <= 0 || h <= 0; }
    [[nodiscard]] constexpr i32 Right() const noexcept { return x + w; }
    [[nodiscard]] constexpr i32 Bottom() const noexcept { return y + h; }
};

struct Segment2D {
    Vec2 a{};
    Vec2 b{};

    constexpr bool operator==(const Segment2D&) const noexcept = default;
    [[nodiscard]] constexpr f32 LengthSq() const noexcept { return math::DistanceSq(a, b); }
    [[nodiscard]] inline f32 Length() const noexcept { return math::Distance(a, b); }
    [[nodiscard]] constexpr Vec2 at(f32 t) const noexcept { return math::Lerp(a, b, t); }
    [[nodiscard]] constexpr Vec2 ClosestPoint(Vec2 p) const noexcept {
        const Vec2 ab = b - a;
        const f32 denom = math::Dot(ab, ab);
        if (!(denom > 0.0f)) return a;
        return a + ab * math::Saturate(math::Dot(p - a, ab) / denom);
    }
};

struct Triangle2D {
    Vec2 a{};
    Vec2 b{};
    Vec2 c{};

    constexpr bool operator==(const Triangle2D&) const noexcept = default;
    [[nodiscard]] constexpr f32 SignedArea() const noexcept {
        return kBoundsHalf * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    }
    [[nodiscard]] constexpr f32 Area() const noexcept {
        const f32 s = SignedArea();
        return s < 0.0f ? -s : s;
    }
    [[nodiscard]] constexpr Vec2 Centroid() const noexcept { return (a + b + c) * kTriangleCentroidScale; }
};

struct Quad2D {
    std::array<Vec2, kQuadVertexCount> vertices{};

    constexpr bool operator==(const Quad2D&) const noexcept = default;
    [[nodiscard]] constexpr std::array<Triangle2D, 2> ToTriangles(QuadOrder order = QuadOrder::LoopCCW) const noexcept {
        const auto idx = QuadTriangleIndices(order);
        return {{
            Triangle2D{vertices[idx[0]], vertices[idx[1]], vertices[idx[2]]},
            Triangle2D{vertices[idx[kQuadSecondTriOffset + 0u]], vertices[idx[kQuadSecondTriOffset + 1u]],
                       vertices[idx[kQuadSecondTriOffset + 2u]]},
        }};
    }
};

namespace core {

using ::IRect;
using ::kBoundsDouble;
using ::kBoundsHalf;
using ::kTriangleCentroidScale;
using ::Quad2D;
using ::Rect;
using ::Segment2D;
using ::Triangle2D;

} // namespace core
