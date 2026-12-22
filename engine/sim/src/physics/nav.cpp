#include "nav_impl.hpp"

#include <algorithm>

namespace nav {

NavMesh::NavMesh() : impl_(std::make_unique<Impl>()) {}
NavMesh::~NavMesh() = default;
NavMesh::NavMesh(NavMesh&&) noexcept = default;
NavMesh& NavMesh::operator=(NavMesh&&) noexcept = default;

cstr NavMesh::backend_name() noexcept {
#if defined(ENGINE_HAS_RECAST)
    return "recast+detour";
#else
    return "fallback";
#endif
}

bool NavMesh::valid() const noexcept {
    if (!impl_) return false;
#if defined(ENGINE_HAS_RECAST)
    return impl_->nav_mesh != nullptr && impl_->nav_query != nullptr;
#else
    return impl_->built;
#endif
}

Opt<Vec3> NavMesh::find_nearest_point(Vec3 position, Vec3 half_extents) const {
    if (!valid()) return std::nullopt;
#if defined(ENGINE_HAS_RECAST)
    dtQueryFilter filter;
    const f32 center[3] = {position.x, position.y, position.z};
    const f32 ext[3] = {half_extents.x, half_extents.y, half_extents.z};
    dtPolyRef ref = 0;
    f32 nearest[3] = {0.0f, 0.0f, 0.0f};
    if (dtStatusFailed(impl_->nav_query->findNearestPoly(center, ext, &filter, &ref, nearest)) || ref == 0) {
        return std::nullopt;
    }
    return Vec3{nearest[0], nearest[1], nearest[2]};
#else
    (void)half_extents;
    return Vec3{
        std::clamp(position.x, impl_->bounds_min.x, impl_->bounds_max.x),
        std::clamp(position.y, impl_->bounds_min.y, impl_->bounds_max.y),
        std::clamp(position.z, impl_->bounds_min.z, impl_->bounds_max.z),
    };
#endif
}

NavPath NavMesh::find_path(Vec3 start, Vec3 end, Vec3 half_extents) const {
    NavPath out{};
    if (!valid()) return out;
#if defined(ENGINE_HAS_RECAST)
    dtQueryFilter filter;
    const f32 s_pos[3] = {start.x, start.y, start.z};
    const f32 e_pos[3] = {end.x, end.y, end.z};
    const f32 ext[3] = {half_extents.x, half_extents.y, half_extents.z};

    dtPolyRef start_ref = 0;
    dtPolyRef end_ref = 0;
    f32 s_near[3]{};
    f32 e_near[3]{};
    if (dtStatusFailed(impl_->nav_query->findNearestPoly(s_pos, ext, &filter, &start_ref, s_near)) || start_ref == 0) {
        return out;
    }
    if (dtStatusFailed(impl_->nav_query->findNearestPoly(e_pos, ext, &filter, &end_ref, e_near)) || end_ref == 0) {
        return out;
    }

    constexpr int kMaxPolys = 256;
    dtPolyRef polys[kMaxPolys];
    int poly_count = 0;
    if (dtStatusFailed(
            impl_->nav_query->findPath(start_ref, end_ref, s_near, e_near, &filter, polys, &poly_count, kMaxPolys)) ||
        poly_count <= 0) {
        return out;
    }

    f32 straight[kMaxPolys * 3];
    int straight_count = 0;
    if (dtStatusFailed(impl_->nav_query->findStraightPath(s_near, e_near, polys, poly_count, straight, nullptr, nullptr,
                                                          &straight_count, kMaxPolys)) ||
        straight_count <= 0) {
        return out;
    }

    out.found = true;
    out.waypoints.reserve(static_cast<usize>(straight_count));
    for (int i = 0; i < straight_count; ++i) {
        out.waypoints.emplace_back(straight[i * 3 + 0], straight[i * 3 + 1], straight[i * 3 + 2]);
    }
    return out;
#else
    const auto s = find_nearest_point(start, half_extents);
    const auto e = find_nearest_point(end, half_extents);
    if (!s || !e) return out;
    out.found = true;
    out.waypoints = {*s, *e};
    return out;
#endif
}

} // namespace nav
