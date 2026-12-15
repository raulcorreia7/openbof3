#include <engine/sim/nav.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(ENGINE_HAS_RECAST)
#  if defined(__GNUC__) || defined(__clang__)
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Wconversion"
#    pragma GCC diagnostic ignored "-Wsign-conversion"
#    pragma GCC diagnostic ignored "-Wunused-parameter"
#  endif
#  include <DetourNavMesh.h>
#  include <DetourNavMeshBuilder.h>
#  include <DetourNavMeshQuery.h>
#  include <Recast.h>
#  if defined(__GNUC__) || defined(__clang__)
#    pragma GCC diagnostic pop
#  endif
#endif

namespace engine::nav {

struct NavMesh::Impl {
#if defined(ENGINE_HAS_RECAST)
    dtNavMesh* nav_mesh = nullptr;
    dtNavMeshQuery* nav_query = nullptr;

    ~Impl() { reset(); }

    void reset() noexcept {
        if (nav_query != nullptr) {
            dtFreeNavMeshQuery(nav_query);
            nav_query = nullptr;
        }
        if (nav_mesh != nullptr) {
            dtFreeNavMesh(nav_mesh);
            nav_mesh = nullptr;
        }
    }
#else
    Vec3 bounds_min{0.0f};
    Vec3 bounds_max{0.0f};
    bool built = false;
#endif
};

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

bool NavMesh::build_from_triangles(Span<const Vec3> vertices, Span<const u32> indices, const NavMeshConfig& cfg) {
    if (!impl_ || vertices.empty() || indices.size() < 3u || (indices.size() % 3u) != 0u) return false;
    if (cfg.cell_size <= 0.0f || cfg.cell_height <= 0.0f) return false;

#if defined(ENGINE_HAS_RECAST)
    impl_->reset();

    std::vector<f32> verts(vertices.size() * 3u);
    Vec3 bmin = vertices[0];
    Vec3 bmax = vertices[0];
    for (usize i = 0; i < vertices.size(); ++i) {
        const Vec3& v = vertices[i];
        verts[i * 3u + 0u] = v.x;
        verts[i * 3u + 1u] = v.y;
        verts[i * 3u + 2u] = v.z;
        bmin.x = std::min(bmin.x, v.x);
        bmin.y = std::min(bmin.y, v.y);
        bmin.z = std::min(bmin.z, v.z);
        bmax.x = std::max(bmax.x, v.x);
        bmax.y = std::max(bmax.y, v.y);
        bmax.z = std::max(bmax.z, v.z);
    }

    std::vector<int> tris(indices.size());
    for (usize i = 0; i < indices.size(); ++i) {
        if (indices[i] >= vertices.size()) return false;
        tris[i] = static_cast<int>(indices[i]);
    }
    const int ntris = static_cast<int>(indices.size() / 3u);
    const int nverts = static_cast<int>(vertices.size());

    rcContext ctx(false);
    rcConfig rcfg{};
    rcfg.cs = cfg.cell_size;
    rcfg.ch = cfg.cell_height;
    rcfg.walkableSlopeAngle = cfg.agent_max_slope_deg;
    rcfg.walkableHeight = static_cast<int>(std::ceil(cfg.agent_height / rcfg.ch));
    rcfg.walkableClimb = static_cast<int>(std::floor(cfg.agent_max_climb / rcfg.ch));
    rcfg.walkableRadius = static_cast<int>(std::ceil(cfg.agent_radius / rcfg.cs));
    rcfg.maxEdgeLen = static_cast<int>(12.0f / rcfg.cs);
    rcfg.maxSimplificationError = 1.3f;
    rcfg.minRegionArea = 8;
    rcfg.mergeRegionArea = 20;
    rcfg.maxVertsPerPoly = 6;
    rcfg.detailSampleDist = 6.0f * rcfg.cs;
    rcfg.detailSampleMaxError = 1.0f * rcfg.ch;
    rcfg.bmin[0] = bmin.x;
    rcfg.bmin[1] = bmin.y;
    rcfg.bmin[2] = bmin.z;
    rcfg.bmax[0] = bmax.x;
    rcfg.bmax[1] = bmax.y;
    rcfg.bmax[2] = bmax.z;
    rcCalcGridSize(rcfg.bmin, rcfg.bmax, rcfg.cs, &rcfg.width, &rcfg.height);

    std::unique_ptr<rcHeightfield, decltype(&rcFreeHeightField)> solid(rcAllocHeightfield(), &rcFreeHeightField);
    if (!solid || !rcCreateHeightfield(&ctx, *solid, rcfg.width, rcfg.height, rcfg.bmin, rcfg.bmax, rcfg.cs, rcfg.ch)) {
        return false;
    }

    std::vector<u8> tri_areas(static_cast<usize>(ntris), 0u);
    rcMarkWalkableTriangles(&ctx, rcfg.walkableSlopeAngle, verts.data(), nverts, tris.data(), ntris, tri_areas.data());
    if (!rcRasterizeTriangles(&ctx, verts.data(), nverts, tris.data(), tri_areas.data(), ntris, *solid,
                              rcfg.walkableClimb)) {
        return false;
    }
    rcFilterLowHangingWalkableObstacles(&ctx, rcfg.walkableClimb, *solid);
    rcFilterLedgeSpans(&ctx, rcfg.walkableHeight, rcfg.walkableClimb, *solid);
    rcFilterWalkableLowHeightSpans(&ctx, rcfg.walkableHeight, *solid);

    std::unique_ptr<rcCompactHeightfield, decltype(&rcFreeCompactHeightfield)> chf(rcAllocCompactHeightfield(),
                                                                                   &rcFreeCompactHeightfield);
    if (!chf || !rcBuildCompactHeightfield(&ctx, rcfg.walkableHeight, rcfg.walkableClimb, *solid, *chf)) return false;
    if (!rcErodeWalkableArea(&ctx, rcfg.walkableRadius, *chf)) return false;
    if (!rcBuildDistanceField(&ctx, *chf)) return false;
    if (!rcBuildRegions(&ctx, *chf, 0, rcfg.minRegionArea, rcfg.mergeRegionArea)) return false;

    std::unique_ptr<rcContourSet, decltype(&rcFreeContourSet)> cset(rcAllocContourSet(), &rcFreeContourSet);
    if (!cset || !rcBuildContours(&ctx, *chf, rcfg.maxSimplificationError, rcfg.maxEdgeLen, *cset)) return false;

    std::unique_ptr<rcPolyMesh, decltype(&rcFreePolyMesh)> pmesh(rcAllocPolyMesh(), &rcFreePolyMesh);
    if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, rcfg.maxVertsPerPoly, *pmesh)) return false;

    std::unique_ptr<rcPolyMeshDetail, decltype(&rcFreePolyMeshDetail)> dmesh(rcAllocPolyMeshDetail(),
                                                                             &rcFreePolyMeshDetail);
    if (!dmesh ||
        !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, rcfg.detailSampleDist, rcfg.detailSampleMaxError, *dmesh)) {
        return false;
    }

    for (int i = 0; i < pmesh->npolys; ++i) {
        if (pmesh->areas[i] == RC_WALKABLE_AREA) {
            pmesh->flags[i] = 1u;
        }
    }

    dtNavMeshCreateParams params{};
    params.verts = pmesh->verts;
    params.vertCount = pmesh->nverts;
    params.polys = pmesh->polys;
    params.polyAreas = pmesh->areas;
    params.polyFlags = pmesh->flags;
    params.polyCount = pmesh->npolys;
    params.nvp = pmesh->nvp;
    params.detailMeshes = dmesh->meshes;
    params.detailVerts = dmesh->verts;
    params.detailVertsCount = dmesh->nverts;
    params.detailTris = dmesh->tris;
    params.detailTriCount = dmesh->ntris;
    params.walkableHeight = cfg.agent_height;
    params.walkableRadius = cfg.agent_radius;
    params.walkableClimb = cfg.agent_max_climb;
    rcVcopy(params.bmin, pmesh->bmin);
    rcVcopy(params.bmax, pmesh->bmax);
    params.cs = rcfg.cs;
    params.ch = rcfg.ch;
    params.buildBvTree = true;

    unsigned char* nav_data = nullptr;
    int nav_data_size = 0;
    if (!dtCreateNavMeshData(&params, &nav_data, &nav_data_size)) return false;

    impl_->nav_mesh = dtAllocNavMesh();
    if (!impl_->nav_mesh) {
        dtFree(nav_data);
        return false;
    }
    if (dtStatusFailed(impl_->nav_mesh->init(nav_data, nav_data_size, DT_TILE_FREE_DATA))) {
        dtFree(nav_data);
        impl_->reset();
        return false;
    }
    impl_->nav_query = dtAllocNavMeshQuery();
    if (!impl_->nav_query || dtStatusFailed(impl_->nav_query->init(impl_->nav_mesh, 2048))) {
        impl_->reset();
        return false;
    }
    return true;
#else
    impl_->bounds_min = vertices[0];
    impl_->bounds_max = vertices[0];
    for (const Vec3& v : vertices) {
        impl_->bounds_min.x = std::min(impl_->bounds_min.x, v.x);
        impl_->bounds_min.y = std::min(impl_->bounds_min.y, v.y);
        impl_->bounds_min.z = std::min(impl_->bounds_min.z, v.z);
        impl_->bounds_max.x = std::max(impl_->bounds_max.x, v.x);
        impl_->bounds_max.y = std::max(impl_->bounds_max.y, v.y);
        impl_->bounds_max.z = std::max(impl_->bounds_max.z, v.z);
    }
    impl_->built = true;
    return true;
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
        out.waypoints.push_back(Vec3{straight[i * 3 + 0], straight[i * 3 + 1], straight[i * 3 + 2]});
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

} // namespace engine::nav
