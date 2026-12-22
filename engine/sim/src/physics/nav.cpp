#include <engine/sim/nav.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(ENGINE_HAS_RECAST)
  #if defined(__GNUC__) || defined(__clang__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wconversion"
    #pragma GCC diagnostic ignored "-Wsign-conversion"
    #pragma GCC diagnostic ignored "-Wunused-parameter"
  #endif
  #include <DetourNavMesh.h>
  #include <DetourNavMeshBuilder.h>
  #include <DetourNavMeshQuery.h>
  #include <Recast.h>
  #if defined(__GNUC__) || defined(__clang__)
    #pragma GCC diagnostic pop
  #endif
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

namespace {

[[nodiscard]] bool valid_nav_build_input(Span<const Vec3> vertices, Span<const u32> indices,
                                         const NavMeshConfig& cfg) noexcept {
    if (vertices.empty() || indices.size() < 3u || (indices.size() % 3u) != 0u) return false;
    return cfg.cell_size > 0.0f && cfg.cell_height > 0.0f;
}

#if defined(ENGINE_HAS_RECAST)
struct NavBuildGeometry {
    std::vector<f32> verts;
    std::vector<int> tris;
    Vec3 bmin{};
    Vec3 bmax{};
};

using HeightfieldPtr = std::unique_ptr<rcHeightfield, decltype(&rcFreeHeightField)>;
using CompactHeightfieldPtr = std::unique_ptr<rcCompactHeightfield, decltype(&rcFreeCompactHeightfield)>;
using ContourSetPtr = std::unique_ptr<rcContourSet, decltype(&rcFreeContourSet)>;
using PolyMeshPtr = std::unique_ptr<rcPolyMesh, decltype(&rcFreePolyMesh)>;
using PolyMeshDetailPtr = std::unique_ptr<rcPolyMeshDetail, decltype(&rcFreePolyMeshDetail)>;

[[nodiscard]] bool prepare_nav_geometry(Span<const Vec3> vertices, Span<const u32> indices, NavBuildGeometry& out) {
    out.verts.resize(vertices.size() * 3u);
    out.bmin = vertices[0];
    out.bmax = vertices[0];
    for (usize i = 0; i < vertices.size(); ++i) {
        const Vec3& v = vertices[i];
        out.verts[i * 3u + 0u] = v.x;
        out.verts[i * 3u + 1u] = v.y;
        out.verts[i * 3u + 2u] = v.z;
        out.bmin.x = std::min(out.bmin.x, v.x);
        out.bmin.y = std::min(out.bmin.y, v.y);
        out.bmin.z = std::min(out.bmin.z, v.z);
        out.bmax.x = std::max(out.bmax.x, v.x);
        out.bmax.y = std::max(out.bmax.y, v.y);
        out.bmax.z = std::max(out.bmax.z, v.z);
    }

    out.tris.resize(indices.size());
    for (usize i = 0; i < indices.size(); ++i) {
        if (indices[i] >= vertices.size()) return false;
        out.tris[i] = static_cast<int>(indices[i]);
    }
    return true;
}

[[nodiscard]] rcConfig make_recast_config(const NavMeshConfig& cfg, const Vec3& bmin, const Vec3& bmax) noexcept {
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
    return rcfg;
}

[[nodiscard]] bool build_compact_heightfield(rcContext& ctx, const rcConfig& rcfg, const NavBuildGeometry& geom,
                                             CompactHeightfieldPtr& out_chf) {
    HeightfieldPtr solid(rcAllocHeightfield(), &rcFreeHeightField);
    if (!solid || !rcCreateHeightfield(&ctx, *solid, rcfg.width, rcfg.height, rcfg.bmin, rcfg.bmax, rcfg.cs, rcfg.ch)) {
        return false;
    }

    const int nverts = static_cast<int>(geom.verts.size() / 3u);
    const int ntris = static_cast<int>(geom.tris.size() / 3u);
    std::vector<u8> tri_areas(static_cast<usize>(ntris), 0u);
    rcMarkWalkableTriangles(&ctx, rcfg.walkableSlopeAngle, geom.verts.data(), nverts, geom.tris.data(), ntris,
                            tri_areas.data());
    if (!rcRasterizeTriangles(&ctx, geom.verts.data(), nverts, geom.tris.data(), tri_areas.data(), ntris, *solid,
                              rcfg.walkableClimb)) {
        return false;
    }
    rcFilterLowHangingWalkableObstacles(&ctx, rcfg.walkableClimb, *solid);
    rcFilterLedgeSpans(&ctx, rcfg.walkableHeight, rcfg.walkableClimb, *solid);
    rcFilterWalkableLowHeightSpans(&ctx, rcfg.walkableHeight, *solid);

    out_chf.reset(rcAllocCompactHeightfield());
    if (!out_chf || !rcBuildCompactHeightfield(&ctx, rcfg.walkableHeight, rcfg.walkableClimb, *solid, *out_chf)) {
        return false;
    }
    if (!rcErodeWalkableArea(&ctx, rcfg.walkableRadius, *out_chf)) return false;
    if (!rcBuildDistanceField(&ctx, *out_chf)) return false;
    return rcBuildRegions(&ctx, *out_chf, 0, rcfg.minRegionArea, rcfg.mergeRegionArea);
}

[[nodiscard]] bool build_poly_meshes(rcContext& ctx, const rcConfig& rcfg, rcCompactHeightfield& chf,
                                     PolyMeshPtr& out_pmesh, PolyMeshDetailPtr& out_dmesh) {
    ContourSetPtr cset(rcAllocContourSet(), &rcFreeContourSet);
    if (!cset || !rcBuildContours(&ctx, chf, rcfg.maxSimplificationError, rcfg.maxEdgeLen, *cset)) return false;

    out_pmesh.reset(rcAllocPolyMesh());
    if (!out_pmesh || !rcBuildPolyMesh(&ctx, *cset, rcfg.maxVertsPerPoly, *out_pmesh)) return false;

    out_dmesh.reset(rcAllocPolyMeshDetail());
    if (!out_dmesh ||
        !rcBuildPolyMeshDetail(&ctx, *out_pmesh, chf, rcfg.detailSampleDist, rcfg.detailSampleMaxError, *out_dmesh)) {
        return false;
    }

    for (int i = 0; i < out_pmesh->npolys; ++i) {
        if (out_pmesh->areas[i] == RC_WALKABLE_AREA) {
            out_pmesh->flags[i] = 1u;
        }
    }
    return true;
}

[[nodiscard]] bool init_detour_navmesh(const rcPolyMesh& pmesh, const rcPolyMeshDetail& dmesh, const NavMeshConfig& cfg,
                                       const rcConfig& rcfg, dtNavMesh*& out_nav_mesh, dtNavMeshQuery*& out_nav_query) {
    dtNavMeshCreateParams params{};
    params.verts = pmesh.verts;
    params.vertCount = pmesh.nverts;
    params.polys = pmesh.polys;
    params.polyAreas = pmesh.areas;
    params.polyFlags = pmesh.flags;
    params.polyCount = pmesh.npolys;
    params.nvp = pmesh.nvp;
    params.detailMeshes = dmesh.meshes;
    params.detailVerts = dmesh.verts;
    params.detailVertsCount = dmesh.nverts;
    params.detailTris = dmesh.tris;
    params.detailTriCount = dmesh.ntris;
    params.walkableHeight = cfg.agent_height;
    params.walkableRadius = cfg.agent_radius;
    params.walkableClimb = cfg.agent_max_climb;
    rcVcopy(params.bmin, pmesh.bmin);
    rcVcopy(params.bmax, pmesh.bmax);
    params.cs = rcfg.cs;
    params.ch = rcfg.ch;
    params.buildBvTree = true;

    unsigned char* nav_data = nullptr;
    int nav_data_size = 0;
    if (!dtCreateNavMeshData(&params, &nav_data, &nav_data_size)) return false;

    out_nav_mesh = dtAllocNavMesh();
    if (!out_nav_mesh) {
        dtFree(nav_data);
        return false;
    }
    if (dtStatusFailed(out_nav_mesh->init(nav_data, nav_data_size, DT_TILE_FREE_DATA))) {
        dtFree(nav_data);
        return false;
    }
    out_nav_query = dtAllocNavMeshQuery();
    return out_nav_query != nullptr && !dtStatusFailed(out_nav_query->init(out_nav_mesh, 2048));
}
#else
void compute_vertex_bounds(Span<const Vec3> vertices, Vec3& out_min, Vec3& out_max) noexcept {
    out_min = vertices[0];
    out_max = vertices[0];
    for (const Vec3& v : vertices) {
        out_min.x = std::min(out_min.x, v.x);
        out_min.y = std::min(out_min.y, v.y);
        out_min.z = std::min(out_min.z, v.z);
        out_max.x = std::max(out_max.x, v.x);
        out_max.y = std::max(out_max.y, v.y);
        out_max.z = std::max(out_max.z, v.z);
    }
}
#endif

} // namespace

bool NavMesh::build_from_triangles(Span<const Vec3> vertices, Span<const u32> indices, const NavMeshConfig& cfg) {
    if (!impl_ || !valid_nav_build_input(vertices, indices, cfg)) return false;

#if defined(ENGINE_HAS_RECAST)
    impl_->reset();

    NavBuildGeometry geom{};
    if (!prepare_nav_geometry(vertices, indices, geom)) return false;

    rcContext ctx(false);
    const rcConfig rcfg = make_recast_config(cfg, geom.bmin, geom.bmax);

    CompactHeightfieldPtr chf(nullptr, &rcFreeCompactHeightfield);
    if (!build_compact_heightfield(ctx, rcfg, geom, chf)) return false;

    PolyMeshPtr pmesh(nullptr, &rcFreePolyMesh);
    PolyMeshDetailPtr dmesh(nullptr, &rcFreePolyMeshDetail);
    if (!build_poly_meshes(ctx, rcfg, *chf, pmesh, dmesh)) return false;

    if (!init_detour_navmesh(*pmesh, *dmesh, cfg, rcfg, impl_->nav_mesh, impl_->nav_query)) {
        impl_->reset();
        return false;
    }
    return true;
#else
    compute_vertex_bounds(vertices, impl_->bounds_min, impl_->bounds_max);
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

} // namespace engine::nav
