#include "nav_impl.hpp"

#include <algorithm>
#include <limits>
#include <new>
#include <vector>

namespace nav {

namespace {

#if defined(ENGINE_HAS_RECAST)
constexpr usize kInitialNavPolyCapacity = 256u;
constexpr usize kNavPolyGrowthFactor = 2u;
constexpr usize kCoordsPerVertex = 3u;

[[nodiscard]] usize next_nav_capacity(usize current, usize upper_bound) noexcept {
    if (current >= upper_bound) return 0u;
    if (current > upper_bound / kNavPolyGrowthFactor) return upper_bound;
    return current * kNavPolyGrowthFactor;
}

[[nodiscard]] bool find_poly_corridor(const dtNavMeshQuery& query, dtPolyRef start_ref, dtPolyRef end_ref,
                                      const f32* start_pos, const f32* end_pos, const dtQueryFilter& filter,
                                      std::vector<dtPolyRef>& out_polys) {
    const auto max_polys = static_cast<usize>(std::numeric_limits<int>::max());
    usize capacity = std::min(kInitialNavPolyCapacity, max_polys);
    for (;;) {
        out_polys.resize(capacity);
        int poly_count = 0;
        const dtStatus status = query.findPath(start_ref, end_ref, start_pos, end_pos, &filter, out_polys.data(),
                                               &poly_count, static_cast<int>(capacity));
        if (dtStatusFailed(status) || poly_count <= 0) return false;
        if (!dtStatusDetail(status, DT_BUFFER_TOO_SMALL)) {
            out_polys.resize(static_cast<usize>(poly_count));
            return true;
        }
        capacity = next_nav_capacity(capacity, max_polys);
        if (capacity == 0u) return false;
    }
}

[[nodiscard]] bool find_straight_waypoints(const dtNavMeshQuery& query, const f32* start_pos, const f32* end_pos,
                                           const std::vector<dtPolyRef>& polys, std::vector<f32>& out_straight,
                                           int& out_count) {
    const usize max_verts = std::min<usize>(static_cast<usize>(std::numeric_limits<int>::max()),
                                            std::numeric_limits<usize>::max() / kCoordsPerVertex);
    usize capacity = std::min(std::max(kInitialNavPolyCapacity, polys.size()), max_verts);
    for (;;) {
        out_straight.resize(capacity * kCoordsPerVertex);
        int straight_count = 0;
        const dtStatus status =
            query.findStraightPath(start_pos, end_pos, polys.data(), static_cast<int>(polys.size()),
                                   out_straight.data(), nullptr, nullptr, &straight_count, static_cast<int>(capacity));
        if (dtStatusFailed(status) || straight_count <= 0) return false;
        if (!dtStatusDetail(status, DT_BUFFER_TOO_SMALL)) {
            out_count = straight_count;
            return true;
        }
        capacity = next_nav_capacity(capacity, max_verts);
        if (capacity == 0u) return false;
    }
}
#endif

} // namespace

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
    const f32 center[kCoordsPerVertex] = {position.x, position.y, position.z};
    const f32 ext[kCoordsPerVertex] = {half_extents.x, half_extents.y, half_extents.z};
    dtPolyRef ref = 0;
    f32 nearest[kCoordsPerVertex] = {0.0f, 0.0f, 0.0f};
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
    const f32 s_pos[kCoordsPerVertex] = {start.x, start.y, start.z};
    const f32 e_pos[kCoordsPerVertex] = {end.x, end.y, end.z};
    const f32 ext[kCoordsPerVertex] = {half_extents.x, half_extents.y, half_extents.z};

    dtPolyRef start_ref = 0;
    dtPolyRef end_ref = 0;
    f32 s_near[kCoordsPerVertex]{};
    f32 e_near[kCoordsPerVertex]{};
    if (dtStatusFailed(impl_->nav_query->findNearestPoly(s_pos, ext, &filter, &start_ref, s_near)) || start_ref == 0) {
        return out;
    }
    if (dtStatusFailed(impl_->nav_query->findNearestPoly(e_pos, ext, &filter, &end_ref, e_near)) || end_ref == 0) {
        return out;
    }

    try {
        std::vector<dtPolyRef> polys;
        if (!find_poly_corridor(*impl_->nav_query, start_ref, end_ref, s_near, e_near, filter, polys)) {
            return out;
        }

        std::vector<f32> straight;
        int straight_count = 0;
        if (!find_straight_waypoints(*impl_->nav_query, s_near, e_near, polys, straight, straight_count)) {
            return out;
        }

        out.found = true;
        out.waypoints.reserve(static_cast<usize>(straight_count));
        for (int i = 0; i < straight_count; ++i) {
            const usize base = static_cast<usize>(i) * kCoordsPerVertex;
            out.waypoints.emplace_back(straight[base], straight[base + 1u], straight[base + 2u]);
        }
        return out;
    } catch (const std::bad_alloc&) {
        return NavPath{};
    }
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
