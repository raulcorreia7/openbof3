#pragma once

// Zero-prefix 2D/3D geometric primitives (idTech-style short names + compatibility aliases)
// and ray intersection helpers built on top of GLM vectors.

#include <engine/base/math/scalar.hpp>
#include <engine/base/math/vector.hpp>
#include <engine/base/quad_geometry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

inline constexpr f32 kBoundsHalf = 0.5f;
inline constexpr f32 kBoundsDouble = 2.0f;
inline constexpr usize kFrustumPlaneCount = 6u;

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

using Rect2D = Rect;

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

struct Segment3D {
    Vec3 a{};
    Vec3 b{};

    constexpr bool operator==(const Segment3D&) const noexcept = default;
    [[nodiscard]] constexpr f32 length_sq() const noexcept { return math::distance_sq(a, b); }
    [[nodiscard]] inline f32 length() const noexcept { return math::distance(a, b); }
    [[nodiscard]] constexpr Vec3 at(f32 t) const noexcept { return math::lerp(a, b, t); }
    [[nodiscard]] constexpr Vec3 closest_point(Vec3 p) const noexcept {
        const Vec3 ab = b - a;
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
    [[nodiscard]] constexpr Vec2 centroid() const noexcept { return (a + b + c) * (1.0f / 3.0f); }
};

struct Triangle3D {
    Vec3 a{};
    Vec3 b{};
    Vec3 c{};

    constexpr bool operator==(const Triangle3D&) const noexcept = default;
    [[nodiscard]] constexpr Vec3 centroid() const noexcept { return (a + b + c) * (1.0f / 3.0f); }
    [[nodiscard]] inline f32 area() const noexcept { return kBoundsHalf * math::length(math::cross(b - a, c - a)); }
    [[nodiscard]] inline Vec3 normal() const noexcept { return math::safe_normalize(math::cross(b - a, c - a)); }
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

struct Quad3D {
    std::array<Vec3, kQuadVertexCount> vertices{};

    constexpr bool operator==(const Quad3D&) const noexcept = default;
    [[nodiscard]] constexpr std::array<Triangle3D, 2>
    to_triangles(QuadOrder order = QuadOrder::LoopCCW) const noexcept {
        const auto idx = quad_triangle_indices(order);
        return {{
            Triangle3D{vertices[idx[0]], vertices[idx[1]], vertices[idx[2]]},
            Triangle3D{vertices[idx[3]], vertices[idx[4]], vertices[idx[5]]},
        }};
    }
};

struct Bounds {
    Vec3 min{std::numeric_limits<f32>::infinity()};
    Vec3 max{-std::numeric_limits<f32>::infinity()};

    constexpr bool operator==(const Bounds&) const noexcept = default;

    [[nodiscard]] constexpr bool valid() const noexcept { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }
    [[nodiscard]] constexpr Vec3 center() const noexcept { return (min + max) * kBoundsHalf; }
    // Half-extents from center to the max corner.
    [[nodiscard]] constexpr Vec3 extents() const noexcept { return (max - min) * kBoundsHalf; }

    constexpr void expand(Vec3 p) noexcept {
        min = math::min(min, p);
        max = math::max(max, p);
    }

    constexpr void expand(const Bounds& o) noexcept {
        if (!o.valid()) return;
        expand(o.min);
        expand(o.max);
    }

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        return valid() && p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z;
    }

    [[nodiscard]] constexpr bool intersects(const Bounds& o) const noexcept {
        return valid() && o.valid() && min.x <= o.max.x && max.x >= o.min.x && min.y <= o.max.y && max.y >= o.min.y &&
               min.z <= o.max.z && max.z >= o.min.z;
    }
};

using AABB3D = Bounds;

struct Sphere {
    Vec3 center{0.0f};
    f32 radius = 0.0f;

    constexpr bool operator==(const Sphere&) const noexcept = default;

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        if (!(radius >= 0.0f)) return false;
        return math::distance_sq(p, center) <= (radius * radius);
    }

    [[nodiscard]] constexpr bool intersects(const Sphere& o) const noexcept {
        if (!(radius >= 0.0f) || !(o.radius >= 0.0f)) return false;
        const f32 r = radius + o.radius;
        return math::distance_sq(o.center, center) <= (r * r);
    }

    [[nodiscard]] constexpr bool intersects(const Bounds& box) const noexcept {
        if (!(radius >= 0.0f) || !box.valid()) return false;
        const Vec3 closest = math::clamp(center, box.min, box.max);
        return math::distance_sq(center, closest) <= (radius * radius);
    }
};

using Sphere3D = Sphere;

struct Ray {
    Vec3 origin{0.0f};
    Vec3 dir{0.0f, 0.0f, -1.0f};

    constexpr bool operator==(const Ray&) const noexcept = default;

    [[nodiscard]] constexpr Vec3 at(f32 t) const noexcept { return origin + dir * t; }
};

using Ray3D = Ray;

// Plane equation: dot(normal, p) + distance >= 0 denotes the inside/front half-space.
struct Plane {
    Vec3 normal{0.0f, 1.0f, 0.0f};
    f32 distance = 0.0f;

    constexpr bool operator==(const Plane&) const noexcept = default;

    [[nodiscard]] constexpr f32 signed_distance(Vec3 p) const noexcept { return math::dot(normal, p) + distance; }
};

using Plane3D = Plane;

struct Frustum {
    std::array<Plane, kFrustumPlaneCount> planes{};

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        return std::ranges::all_of(planes, [p](const Plane& plane) { return plane.signed_distance(p) >= 0.0f; });
    }

    [[nodiscard]] constexpr bool intersects(const Sphere& s) const noexcept {
        if (!(s.radius >= 0.0f)) return false;
        return std::ranges::all_of(planes,
                                   [&s](const Plane& plane) { return plane.signed_distance(s.center) >= -s.radius; });
    }

    [[nodiscard]] constexpr bool intersects(const Bounds& box) const noexcept {
        if (!box.valid()) return false;
        return std::ranges::all_of(planes, [&box](const Plane& plane) {
            const Vec3 p_vertex{
                plane.normal.x >= 0.0f ? box.max.x : box.min.x,
                plane.normal.y >= 0.0f ? box.max.y : box.min.y,
                plane.normal.z >= 0.0f ? box.max.z : box.min.z,
            };
            return plane.signed_distance(p_vertex) >= 0.0f;
        });
    }
};

namespace math_detail {

[[nodiscard]] inline bool is_finite_vec3(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] inline bool clip_ray_slab(f32 origin, f32 dir, f32 bmin, f32 bmax, f32& t_min, f32& t_max) noexcept {
    if (dir == 0.0f) {
        return origin >= bmin && origin <= bmax;
    }
    const f32 inv_dir = 1.0f / dir;
    f32 t0 = (bmin - origin) * inv_dir;
    f32 t1 = (bmax - origin) * inv_dir;
    if (t0 > t1) std::swap(t0, t1);
    t_min = std::max(t_min, t0);
    t_max = std::min(t_max, t1);
    return t_min <= t_max;
}

} // namespace math_detail

// Returns nearest non-negative ray parameter t hitting `box`, or nullopt on miss/invalid ray.
[[nodiscard]] inline std::optional<f32> intersect_ray_aabb(const Ray& ray, const Bounds& box) noexcept {
    if (!box.valid() || !math_detail::is_finite_vec3(ray.origin) || !math_detail::is_finite_vec3(ray.dir)) {
        return std::nullopt;
    }
    const f32 dir_len_sq = math::length_sq(ray.dir);
    if (!(dir_len_sq > 0.0f) || !std::isfinite(dir_len_sq)) {
        return std::nullopt;
    }
    f32 t_min = 0.0f;
    f32 t_max = std::numeric_limits<f32>::infinity();
    if (!math_detail::clip_ray_slab(ray.origin.x, ray.dir.x, box.min.x, box.max.x, t_min, t_max)) return std::nullopt;
    if (!math_detail::clip_ray_slab(ray.origin.y, ray.dir.y, box.min.y, box.max.y, t_min, t_max)) return std::nullopt;
    if (!math_detail::clip_ray_slab(ray.origin.z, ray.dir.z, box.min.z, box.max.z, t_min, t_max)) return std::nullopt;
    return std::isfinite(t_min) ? std::optional<f32>{t_min} : std::nullopt;
}

[[nodiscard]] inline std::optional<f32> intersect_ray_bounds(const Ray& ray, const Bounds& box) noexcept {
    return intersect_ray_aabb(ray, box);
}

// Returns nearest non-negative ray parameter t hitting `sphere`, or nullopt on miss/invalid ray.
[[nodiscard]] inline std::optional<f32> intersect_ray_sphere(const Ray& ray, const Sphere& sphere) noexcept {
    if (!(sphere.radius >= 0.0f) || !std::isfinite(sphere.radius) || !math_detail::is_finite_vec3(ray.origin) ||
        !math_detail::is_finite_vec3(ray.dir) || !math_detail::is_finite_vec3(sphere.center)) {
        return std::nullopt;
    }
    const f32 a = math::length_sq(ray.dir);
    if (!(a > 0.0f) || !std::isfinite(a)) {
        return std::nullopt;
    }
    const Vec3 oc = ray.origin - sphere.center;
    const f32 half_b = math::dot(oc, ray.dir);
    const f32 c = math::length_sq(oc) - sphere.radius * sphere.radius;
    const f32 disc = half_b * half_b - a * c;
    if (!(disc >= 0.0f) || !std::isfinite(disc)) {
        return std::nullopt;
    }
    const f32 sqrt_disc = std::sqrt(disc);
    const f32 t0 = (-half_b - sqrt_disc) / a;
    if (t0 >= 0.0f) return t0;
    const f32 t1 = (-half_b + sqrt_disc) / a;
    return (t1 >= 0.0f) ? std::optional<f32>{t1} : std::nullopt;
}

// Returns non-negative ray parameter t hitting `plane`, or nullopt if parallel/behind/invalid.
[[nodiscard]] inline std::optional<f32> intersect_ray_plane(const Ray& ray, const Plane& plane) noexcept {
    constexpr f32 kParallelEps = 1e-7f;
    if (!math_detail::is_finite_vec3(ray.origin) || !math_detail::is_finite_vec3(ray.dir) ||
        !math_detail::is_finite_vec3(plane.normal) || !std::isfinite(plane.distance)) {
        return std::nullopt;
    }
    const f32 denom = math::dot(plane.normal, ray.dir);
    if (math::near_zero(denom, kParallelEps)) {
        return std::nullopt;
    }
    const f32 t = -plane.signed_distance(ray.origin) / denom;
    if (!std::isfinite(t) || t < 0.0f) {
        return std::nullopt;
    }
    return t;
}

// Moller-Trumbore double-sided ray-triangle intersection returning non-negative ray parameter t.
[[nodiscard]] inline std::optional<f32> intersect_ray_triangle(const Ray& ray, const Triangle3D& tri) noexcept {
    constexpr f32 kEps = 1e-7f;
    if (!math_detail::is_finite_vec3(ray.origin) || !math_detail::is_finite_vec3(ray.dir) ||
        !math_detail::is_finite_vec3(tri.a) || !math_detail::is_finite_vec3(tri.b) ||
        !math_detail::is_finite_vec3(tri.c)) {
        return std::nullopt;
    }
    const Vec3 e1 = tri.b - tri.a;
    const Vec3 e2 = tri.c - tri.a;
    const Vec3 h = math::cross(ray.dir, e2);
    const f32 det = math::dot(e1, h);
    if (math::near_zero(det, kEps)) {
        return std::nullopt;
    }
    const f32 inv_det = 1.0f / det;
    const Vec3 s = ray.origin - tri.a;
    const f32 u = inv_det * math::dot(s, h);
    if (u < 0.0f || u > 1.0f) {
        return std::nullopt;
    }
    const Vec3 q = math::cross(s, e1);
    const f32 v = inv_det * math::dot(ray.dir, q);
    if (v < 0.0f || u + v > 1.0f) {
        return std::nullopt;
    }
    const f32 t = inv_det * math::dot(e2, q);
    if (!std::isfinite(t) || t < 0.0f) {
        return std::nullopt;
    }
    return t;
}

namespace core {

using ::AABB3D;
using ::Bounds;
using ::Frustum;
using ::intersect_ray_aabb;
using ::intersect_ray_bounds;
using ::intersect_ray_plane;
using ::intersect_ray_sphere;
using ::intersect_ray_triangle;
using ::kBoundsDouble;
using ::kBoundsHalf;
using ::kFrustumPlaneCount;
using ::Plane;
using ::Plane3D;
using ::Quad2D;
using ::Quad3D;
using ::Ray;
using ::Ray3D;
using ::Rect;
using ::Rect2D;
using ::Segment2D;
using ::Segment3D;
using ::Sphere;
using ::Sphere3D;
using ::Triangle2D;
using ::Triangle3D;

} // namespace core
