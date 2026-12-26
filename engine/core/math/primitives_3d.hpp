#pragma once

// Zero-prefix 3D geometric primitives and ray intersection helpers built on top of GLM vectors.

#include <engine/core/math/primitives_2d.hpp>
#include <engine/core/math/scalar.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/quad_geometry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

inline constexpr usize kFrustumPlaneCount = 6u;

struct Segment3D {
    Vec3 a{};
    Vec3 b{};

    constexpr bool operator==(const Segment3D&) const noexcept = default;
    [[nodiscard]] constexpr f32 LengthSq() const noexcept { return math::DistanceSq(a, b); }
    [[nodiscard]] inline f32 Length() const noexcept { return math::Distance(a, b); }
    [[nodiscard]] constexpr Vec3 at(f32 t) const noexcept { return math::Lerp(a, b, t); }
    [[nodiscard]] constexpr Vec3 ClosestPoint(Vec3 p) const noexcept {
        const Vec3 ab = b - a;
        const f32 denom = math::Dot(ab, ab);
        if (!(denom > 0.0f)) return a;
        return a + ab * math::Saturate(math::Dot(p - a, ab) / denom);
    }
};

struct Triangle3D {
    Vec3 a{};
    Vec3 b{};
    Vec3 c{};

    constexpr bool operator==(const Triangle3D&) const noexcept = default;
    [[nodiscard]] constexpr Vec3 Centroid() const noexcept { return (a + b + c) * kTriangleCentroidScale; }
    [[nodiscard]] inline f32 Area() const noexcept { return kBoundsHalf * math::Length(math::Cross(b - a, c - a)); }
    [[nodiscard]] inline Vec3 Normal() const noexcept { return math::SafeNormalize(math::Cross(b - a, c - a)); }
};

struct Quad3D {
    std::array<Vec3, kQuadVertexCount> vertices{};

    constexpr bool operator==(const Quad3D&) const noexcept = default;
    [[nodiscard]] constexpr std::array<Triangle3D, 2> ToTriangles(QuadOrder order = QuadOrder::LoopCCW) const noexcept {
        const auto idx = QuadTriangleIndices(order);
        return {{
            Triangle3D{vertices[idx[0]], vertices[idx[1]], vertices[idx[2]]},
            Triangle3D{vertices[idx[kQuadSecondTriOffset + 0u]], vertices[idx[kQuadSecondTriOffset + 1u]],
                       vertices[idx[kQuadSecondTriOffset + 2u]]},
        }};
    }
};

struct Bounds {
    Vec3 min{std::numeric_limits<f32>::infinity()};
    Vec3 max{-std::numeric_limits<f32>::infinity()};

    constexpr bool operator==(const Bounds&) const noexcept = default;

    [[nodiscard]] constexpr bool Valid() const noexcept { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }
    [[nodiscard]] constexpr Vec3 Center() const noexcept { return (min + max) * kBoundsHalf; }
    // Half-extents from center to the max corner.
    [[nodiscard]] constexpr Vec3 Extents() const noexcept { return (max - min) * kBoundsHalf; }

    constexpr void Expand(Vec3 p) noexcept {
        min = math::Min(min, p);
        max = math::Max(max, p);
    }

    constexpr void Expand(const Bounds& o) noexcept {
        if (!o.Valid()) return;
        Expand(o.min);
        Expand(o.max);
    }

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        return Valid() && p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z;
    }

    [[nodiscard]] constexpr bool Intersects(const Bounds& o) const noexcept {
        return Valid() && o.Valid() && min.x <= o.max.x && max.x >= o.min.x && min.y <= o.max.y && max.y >= o.min.y &&
               min.z <= o.max.z && max.z >= o.min.z;
    }
};

struct Sphere {
    Vec3 center{0.0f};
    f32 radius = 0.0f;

    constexpr bool operator==(const Sphere&) const noexcept = default;

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        if (!(radius >= 0.0f)) return false;
        return math::DistanceSq(p, center) <= (radius * radius);
    }

    [[nodiscard]] constexpr bool Intersects(const Sphere& o) const noexcept {
        if (!(radius >= 0.0f) || !(o.radius >= 0.0f)) return false;
        const f32 r = radius + o.radius;
        return math::DistanceSq(o.center, center) <= (r * r);
    }

    [[nodiscard]] constexpr bool Intersects(const Bounds& box) const noexcept {
        if (!(radius >= 0.0f) || !box.Valid()) return false;
        const Vec3 closest = math::Clamp(center, box.min, box.max);
        return math::DistanceSq(center, closest) <= (radius * radius);
    }
};

struct Ray {
    Vec3 origin{0.0f};
    Vec3 dir{0.0f, 0.0f, -1.0f};

    constexpr bool operator==(const Ray&) const noexcept = default;

    [[nodiscard]] constexpr Vec3 at(f32 t) const noexcept { return origin + dir * t; }
};

// Plane equation: dot(normal, p) + distance >= 0 denotes the inside/front half-space.
struct Plane {
    Vec3 normal{0.0f, 1.0f, 0.0f};
    f32 distance = 0.0f;

    constexpr bool operator==(const Plane&) const noexcept = default;

    [[nodiscard]] constexpr f32 SignedDistance(Vec3 p) const noexcept {
        return normal.x * p.x + normal.y * p.y + normal.z * p.z + distance;
    }
};

struct Frustum {
    std::array<Plane, kFrustumPlaneCount> planes{};

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        return std::ranges::all_of(planes, [p](const Plane& plane) { return plane.SignedDistance(p) >= 0.0f; });
    }

    [[nodiscard]] constexpr bool Intersects(const Sphere& s) const noexcept {
        if (!(s.radius >= 0.0f)) return false;
        return std::ranges::all_of(planes,
                                   [&s](const Plane& plane) { return plane.SignedDistance(s.center) >= -s.radius; });
    }

    [[nodiscard]] constexpr bool Intersects(const Bounds& box) const noexcept {
        if (!box.Valid()) return false;
        return std::ranges::all_of(planes, [&box](const Plane& plane) {
            const Vec3 p_vertex{
                plane.normal.x >= 0.0f ? box.max.x : box.min.x,
                plane.normal.y >= 0.0f ? box.max.y : box.min.y,
                plane.normal.z >= 0.0f ? box.max.z : box.min.z,
            };
            return plane.SignedDistance(p_vertex) >= 0.0f;
        });
    }
};

namespace core::math::detail {

[[nodiscard]] inline bool IsFiniteVec3(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] inline bool ClipRaySlab(f32 origin, f32 dir, f32 bmin, f32 bmax, f32& t_min, f32& t_max) noexcept {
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

} // namespace core::math::detail

// Returns nearest non-negative ray parameter t hitting `box`, or nullopt on miss/invalid ray.
[[nodiscard]] inline std::optional<f32> IntersectRayAabb(const Ray& ray, const Bounds& box) noexcept {
    if (!box.Valid() || !math::detail::IsFiniteVec3(ray.origin) || !math::detail::IsFiniteVec3(ray.dir)) {
        return std::nullopt;
    }
    const f32 dir_len_sq = math::LengthSq(ray.dir);
    if (!(dir_len_sq > 0.0f) || !std::isfinite(dir_len_sq)) {
        return std::nullopt;
    }
    f32 t_min = 0.0f;
    f32 t_max = std::numeric_limits<f32>::infinity();
    if (!math::detail::ClipRaySlab(ray.origin.x, ray.dir.x, box.min.x, box.max.x, t_min, t_max)) return std::nullopt;
    if (!math::detail::ClipRaySlab(ray.origin.y, ray.dir.y, box.min.y, box.max.y, t_min, t_max)) return std::nullopt;
    if (!math::detail::ClipRaySlab(ray.origin.z, ray.dir.z, box.min.z, box.max.z, t_min, t_max)) return std::nullopt;
    return std::isfinite(t_min) ? std::optional<f32>{t_min} : std::nullopt;
}

[[nodiscard]] inline std::optional<f32> IntersectRayBounds(const Ray& ray, const Bounds& box) noexcept {
    return IntersectRayAabb(ray, box);
}

// Returns nearest non-negative ray parameter t hitting `sphere`, or nullopt on miss/invalid ray.
[[nodiscard]] inline std::optional<f32> IntersectRaySphere(const Ray& ray, const Sphere& sphere) noexcept {
    if (!(sphere.radius >= 0.0f) || !std::isfinite(sphere.radius) || !math::detail::IsFiniteVec3(ray.origin) ||
        !math::detail::IsFiniteVec3(ray.dir) || !math::detail::IsFiniteVec3(sphere.center)) {
        return std::nullopt;
    }
    const f32 a = math::LengthSq(ray.dir);
    if (!(a > 0.0f) || !std::isfinite(a)) {
        return std::nullopt;
    }
    const Vec3 oc = ray.origin - sphere.center;
    const f32 half_b = math::Dot(oc, ray.dir);
    const f32 c = math::LengthSq(oc) - sphere.radius * sphere.radius;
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
[[nodiscard]] inline std::optional<f32> IntersectRayPlane(const Ray& ray, const Plane& plane) noexcept {
    constexpr f32 kParallelEps = 1e-7f;
    if (!math::detail::IsFiniteVec3(ray.origin) || !math::detail::IsFiniteVec3(ray.dir) ||
        !math::detail::IsFiniteVec3(plane.normal) || !std::isfinite(plane.distance)) {
        return std::nullopt;
    }
    const f32 denom = math::Dot(plane.normal, ray.dir);
    if (math::NearZero(denom, kParallelEps)) {
        return std::nullopt;
    }
    const f32 t = -plane.SignedDistance(ray.origin) / denom;
    if (!std::isfinite(t) || t < 0.0f) {
        return std::nullopt;
    }
    return t;
}

// Moller-Trumbore double-sided ray-triangle intersection returning non-negative ray parameter t.
[[nodiscard]] inline std::optional<f32> IntersectRayTriangle(const Ray& ray, const Triangle3D& tri) noexcept {
    constexpr f32 kEps = 1e-7f;
    if (!math::detail::IsFiniteVec3(ray.origin) || !math::detail::IsFiniteVec3(ray.dir) ||
        !math::detail::IsFiniteVec3(tri.a) || !math::detail::IsFiniteVec3(tri.b) ||
        !math::detail::IsFiniteVec3(tri.c)) {
        return std::nullopt;
    }
    const Vec3 e1 = tri.b - tri.a;
    const Vec3 e2 = tri.c - tri.a;
    const Vec3 h = math::Cross(ray.dir, e2);
    const f32 det = math::Dot(e1, h);
    if (math::NearZero(det, kEps)) {
        return std::nullopt;
    }
    const f32 inv_det = 1.0f / det;
    const Vec3 s = ray.origin - tri.a;
    const f32 u = inv_det * math::Dot(s, h);
    if (u < 0.0f || u > 1.0f) {
        return std::nullopt;
    }
    const Vec3 q = math::Cross(s, e1);
    const f32 v = inv_det * math::Dot(ray.dir, q);
    if (v < 0.0f || u + v > 1.0f) {
        return std::nullopt;
    }
    const f32 t = inv_det * math::Dot(e2, q);
    if (!std::isfinite(t) || t < 0.0f) {
        return std::nullopt;
    }
    return t;
}

namespace core {

using ::Bounds;
using ::Frustum;
using ::IntersectRayAabb;
using ::IntersectRayBounds;
using ::IntersectRayPlane;
using ::IntersectRaySphere;
using ::IntersectRayTriangle;
using ::kFrustumPlaneCount;
using ::Plane;
using ::Quad3D;
using ::Ray;
using ::Segment3D;
using ::Sphere;
using ::Triangle3D;

} // namespace core
