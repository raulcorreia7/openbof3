#pragma once

// Strongly-typed 2D rectangle and 3D bounding volume primitives.

#include <engine/base/math.hpp>
#include <engine/base/scalars.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace core {

inline constexpr f32 kBoundsHalf = 0.5f;
inline constexpr f32 kBoundsDouble = 2.0f;
inline constexpr usize kFrustumPlaneCount = 6u;

struct Rect2D {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;

    constexpr bool operator==(const Rect2D&) const noexcept = default;

    [[nodiscard]] constexpr bool empty() const noexcept { return !(w > 0.0f && h > 0.0f); }

    [[nodiscard]] constexpr f32 right() const noexcept { return x + w; }

    [[nodiscard]] constexpr f32 bottom() const noexcept { return y + h; }

    [[nodiscard]] constexpr Vec2 center() const noexcept { return Vec2{x + w * kBoundsHalf, y + h * kBoundsHalf}; }

    [[nodiscard]] constexpr bool contains(Vec2 p) const noexcept {
        return !empty() && p.x >= x && p.x <= right() && p.y >= y && p.y <= bottom();
    }

    [[nodiscard]] constexpr bool intersects(const Rect2D& o) const noexcept {
        return !empty() && !o.empty() && x < o.right() && right() > o.x && y < o.bottom() && bottom() > o.y;
    }

    [[nodiscard]] constexpr Rect2D intersection(const Rect2D& o) const noexcept {
        if (!intersects(o)) return Rect2D{};
        const f32 nx = std::max(x, o.x);
        const f32 ny = std::max(y, o.y);
        const f32 nr = std::min(right(), o.right());
        const f32 nb = std::min(bottom(), o.bottom());
        return Rect2D{nx, ny, nr - nx, nb - ny};
    }

    [[nodiscard]] constexpr Rect2D union_with(const Rect2D& o) const noexcept {
        if (empty()) return o;
        if (o.empty()) return *this;
        const f32 nx = std::min(x, o.x);
        const f32 ny = std::min(y, o.y);
        const f32 nr = std::max(right(), o.right());
        const f32 nb = std::max(bottom(), o.bottom());
        return Rect2D{nx, ny, nr - nx, nb - ny};
    }

    [[nodiscard]] constexpr Rect2D inset(f32 amount) const noexcept {
        if (empty()) return Rect2D{x, y, 0.0f, 0.0f};
        const f32 nw = std::max(0.0f, w - kBoundsDouble * amount);
        const f32 nh = std::max(0.0f, h - kBoundsDouble * amount);
        return Rect2D{x + (w - nw) * kBoundsHalf, y + (h - nh) * kBoundsHalf, nw, nh};
    }
};

struct AABB3D {
    Vec3 min{std::numeric_limits<f32>::infinity()};
    Vec3 max{-std::numeric_limits<f32>::infinity()};

    constexpr bool operator==(const AABB3D&) const noexcept = default;

    [[nodiscard]] constexpr bool valid() const noexcept { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }

    [[nodiscard]] constexpr Vec3 center() const noexcept { return (min + max) * kBoundsHalf; }

    // Half-extents from center to the max corner.
    [[nodiscard]] constexpr Vec3 extents() const noexcept { return (max - min) * kBoundsHalf; }

    constexpr void expand(Vec3 p) noexcept {
        if (p.x < min.x) min.x = p.x;
        if (p.y < min.y) min.y = p.y;
        if (p.z < min.z) min.z = p.z;
        if (p.x > max.x) max.x = p.x;
        if (p.y > max.y) max.y = p.y;
        if (p.z > max.z) max.z = p.z;
    }

    constexpr void expand(const AABB3D& o) noexcept {
        if (!o.valid()) return;
        expand(o.min);
        expand(o.max);
    }

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        return valid() && p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z;
    }

    [[nodiscard]] constexpr bool intersects(const AABB3D& o) const noexcept {
        return valid() && o.valid() && min.x <= o.max.x && max.x >= o.min.x && min.y <= o.max.y && max.y >= o.min.y &&
               min.z <= o.max.z && max.z >= o.min.z;
    }
};

struct Sphere3D {
    Vec3 center{0.0f};
    f32 radius = 0.0f;

    constexpr bool operator==(const Sphere3D&) const noexcept = default;

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        if (!(radius >= 0.0f)) return false;
        const Vec3 d = p - center;
        return (d.x * d.x + d.y * d.y + d.z * d.z) <= (radius * radius);
    }

    [[nodiscard]] constexpr bool intersects(const Sphere3D& o) const noexcept {
        if (!(radius >= 0.0f && o.radius >= 0.0f)) return false;
        const Vec3 d = o.center - center;
        const f32 r = radius + o.radius;
        return (d.x * d.x + d.y * d.y + d.z * d.z) <= (r * r);
    }

    [[nodiscard]] constexpr bool intersects(const AABB3D& box) const noexcept {
        if (!(radius >= 0.0f) || !box.valid()) return false;
        const f32 cx = std::clamp(center.x, box.min.x, box.max.x);
        const f32 cy = std::clamp(center.y, box.min.y, box.max.y);
        const f32 cz = std::clamp(center.z, box.min.z, box.max.z);
        const f32 dx = center.x - cx;
        const f32 dy = center.y - cy;
        const f32 dz = center.z - cz;
        return (dx * dx + dy * dy + dz * dz) <= (radius * radius);
    }
};

struct Ray3D {
    Vec3 origin{0.0f};
    Vec3 dir{0.0f, 0.0f, -1.0f};

    constexpr bool operator==(const Ray3D&) const noexcept = default;

    [[nodiscard]] constexpr Vec3 at(f32 t) const noexcept { return origin + dir * t; }
};

// Plane equation: dot(normal, p) + distance >= 0 denotes the inside/front half-space.
struct Plane3D {
    Vec3 normal{0.0f, 1.0f, 0.0f};
    f32 distance = 0.0f;

    constexpr bool operator==(const Plane3D&) const noexcept = default;

    [[nodiscard]] constexpr f32 signed_distance(Vec3 p) const noexcept {
        return normal.x * p.x + normal.y * p.y + normal.z * p.z + distance;
    }
};

struct Frustum {
    std::array<Plane3D, kFrustumPlaneCount> planes{};

    [[nodiscard]] constexpr bool contains(Vec3 p) const noexcept {
        for (const Plane3D& plane : planes) {
            if (!(plane.signed_distance(p) >= 0.0f)) return false;
        }
        return true;
    }

    [[nodiscard]] constexpr bool intersects(const Sphere3D& s) const noexcept {
        if (!(s.radius >= 0.0f)) return false;
        for (const Plane3D& plane : planes) {
            if (!(plane.signed_distance(s.center) >= -s.radius)) return false;
        }
        return true;
    }

    [[nodiscard]] constexpr bool intersects(const AABB3D& box) const noexcept {
        if (!box.valid()) return false;
        for (const Plane3D& plane : planes) {
            const Vec3 p_vertex{
                plane.normal.x >= 0.0f ? box.max.x : box.min.x,
                plane.normal.y >= 0.0f ? box.max.y : box.min.y,
                plane.normal.z >= 0.0f ? box.max.z : box.min.z,
            };
            if (!(plane.signed_distance(p_vertex) >= 0.0f)) return false;
        }
        return true;
    }
};

namespace detail {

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

} // namespace detail

// Returns nearest non-negative ray parameter t hitting `box`, or nullopt on miss/invalid ray.
[[nodiscard]] inline Opt<f32> intersect_ray_aabb(const Ray3D& ray, const AABB3D& box) noexcept {
    if (!box.valid() || !detail::is_finite_vec3(ray.origin) || !detail::is_finite_vec3(ray.dir)) {
        return std::nullopt;
    }
    const f32 dir_len_sq = ray.dir.x * ray.dir.x + ray.dir.y * ray.dir.y + ray.dir.z * ray.dir.z;
    if (!(dir_len_sq > 0.0f) || !std::isfinite(dir_len_sq)) {
        return std::nullopt;
    }
    f32 t_min = 0.0f;
    f32 t_max = std::numeric_limits<f32>::infinity();
    if (!detail::clip_ray_slab(ray.origin.x, ray.dir.x, box.min.x, box.max.x, t_min, t_max)) return std::nullopt;
    if (!detail::clip_ray_slab(ray.origin.y, ray.dir.y, box.min.y, box.max.y, t_min, t_max)) return std::nullopt;
    if (!detail::clip_ray_slab(ray.origin.z, ray.dir.z, box.min.z, box.max.z, t_min, t_max)) return std::nullopt;
    return std::isfinite(t_min) ? Opt<f32>{t_min} : std::nullopt;
}

// Returns nearest non-negative ray parameter t hitting `sphere`, or nullopt on miss/invalid ray.
[[nodiscard]] inline Opt<f32> intersect_ray_sphere(const Ray3D& ray, const Sphere3D& sphere) noexcept {
    if (!(sphere.radius >= 0.0f) || !std::isfinite(sphere.radius) || !detail::is_finite_vec3(ray.origin) ||
        !detail::is_finite_vec3(ray.dir) || !detail::is_finite_vec3(sphere.center)) {
        return std::nullopt;
    }
    const f32 a = ray.dir.x * ray.dir.x + ray.dir.y * ray.dir.y + ray.dir.z * ray.dir.z;
    if (!(a > 0.0f) || !std::isfinite(a)) {
        return std::nullopt;
    }
    const Vec3 oc = ray.origin - sphere.center;
    const f32 half_b = oc.x * ray.dir.x + oc.y * ray.dir.y + oc.z * ray.dir.z;
    const f32 c = (oc.x * oc.x + oc.y * oc.y + oc.z * oc.z) - sphere.radius * sphere.radius;
    const f32 disc = half_b * half_b - a * c;
    if (!(disc >= 0.0f) || !std::isfinite(disc)) {
        return std::nullopt;
    }
    const f32 sqrt_disc = std::sqrt(disc);
    const f32 t0 = (-half_b - sqrt_disc) / a;
    if (t0 >= 0.0f) return t0;
    const f32 t1 = (-half_b + sqrt_disc) / a;
    return (t1 >= 0.0f) ? Opt<f32>{t1} : std::nullopt;
}

} // namespace core
