#include <engine/core/memory/arena.hpp>

#include "nav_impl.hpp"

#include <algorithm>
#include <cmath>

namespace sim {

namespace {

constexpr usize kVertsPerTriangle = 3u;

[[nodiscard]] bool ValidNavBuildInput(Span<const Vec3> vertices, Span<const u32> indices,
                                      const NavMeshConfig& cfg) noexcept {
    if (vertices.empty() || indices.size() < kVertsPerTriangle || (indices.size() % kVertsPerTriangle) != 0u)
        return false;
    return cfg.cell_size > 0.0f && cfg.cell_height > 0.0f;
}

#if defined(ENGINE_HAS_RECAST)
constexpr usize kFloatsPerVertex = 3u;
constexpr f32 kMaxEdgeLengthMeters = 12.0f;
constexpr f32 kMaxSimplificationError = 1.3f;
constexpr int kMinRegionAreaCells = 8;
constexpr int kMergeRegionAreaCells = 20;
constexpr int kMaxVertsPerPoly = 6;
constexpr f32 kDetailSampleDistCells = 6.0f;
constexpr int kNavQueryMaxNodes = 2048;

struct NavBuildGeometry {
    MutSpan<f32> verts;
    MutSpan<int> tris;
    Vec3 bmin{};
    Vec3 bmax{};
};

using HeightfieldPtr = std::unique_ptr<rcHeightfield, decltype(&rcFreeHeightField)>;
using CompactHeightfieldPtr = std::unique_ptr<rcCompactHeightfield, decltype(&rcFreeCompactHeightfield)>;
using ContourSetPtr = std::unique_ptr<rcContourSet, decltype(&rcFreeContourSet)>;
using PolyMeshPtr = std::unique_ptr<rcPolyMesh, decltype(&rcFreePolyMesh)>;
using PolyMeshDetailPtr = std::unique_ptr<rcPolyMeshDetail, decltype(&rcFreePolyMeshDetail)>;

[[nodiscard]] bool PrepareNavGeometry(core::memory::Arena& scratch, Span<const Vec3> vertices, Span<const u32> indices,
                                      NavBuildGeometry& out) {
    out.verts = scratch.AllocSpanNoZero<f32>(vertices.size() * kFloatsPerVertex);
    out.tris = scratch.AllocSpanNoZero<int>(indices.size());
    if (out.verts.empty() || out.tris.empty()) return false;
    out.bmin = vertices[0];
    out.bmax = vertices[0];
    for (usize i = 0; i < vertices.size(); ++i) {
        const Vec3& v = vertices[i];
        out.verts[i * kFloatsPerVertex + 0u] = v.x;
        out.verts[i * kFloatsPerVertex + 1u] = v.y;
        out.verts[i * kFloatsPerVertex + 2u] = v.z;
        out.bmin.x = std::min(out.bmin.x, v.x);
        out.bmin.y = std::min(out.bmin.y, v.y);
        out.bmin.z = std::min(out.bmin.z, v.z);
        out.bmax.x = std::max(out.bmax.x, v.x);
        out.bmax.y = std::max(out.bmax.y, v.y);
        out.bmax.z = std::max(out.bmax.z, v.z);
    }

    for (usize i = 0; i < indices.size(); ++i) {
        if (indices[i] >= vertices.size()) return false;
        out.tris[i] = static_cast<int>(indices[i]);
    }
    return true;
}

[[nodiscard]] rcConfig MakeRecastConfig(const NavMeshConfig& cfg, const Vec3& bmin, const Vec3& bmax) noexcept {
    rcConfig rcfg{};
    rcfg.cs = cfg.cell_size;
    rcfg.ch = cfg.cell_height;
    rcfg.walkableSlopeAngle = cfg.agent_max_slope_deg;
    rcfg.walkableHeight = static_cast<int>(std::ceil(cfg.agent_height / rcfg.ch));
    rcfg.walkableClimb = static_cast<int>(std::floor(cfg.agent_max_climb / rcfg.ch));
    rcfg.walkableRadius = static_cast<int>(std::ceil(cfg.agent_radius / rcfg.cs));
    rcfg.maxEdgeLen = static_cast<int>(kMaxEdgeLengthMeters / rcfg.cs);
    rcfg.maxSimplificationError = kMaxSimplificationError;
    rcfg.minRegionArea = kMinRegionAreaCells;
    rcfg.mergeRegionArea = kMergeRegionAreaCells;
    rcfg.maxVertsPerPoly = kMaxVertsPerPoly;
    rcfg.detailSampleDist = kDetailSampleDistCells * rcfg.cs;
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

[[nodiscard]] bool BuildCompactHeightfield(core::memory::Arena& scratch, rcContext& ctx, const rcConfig& rcfg,
                                           const NavBuildGeometry& geom, CompactHeightfieldPtr& out_chf) {
    HeightfieldPtr solid(rcAllocHeightfield(), &rcFreeHeightField);
    if (!solid || !rcCreateHeightfield(&ctx, *solid, rcfg.width, rcfg.height, rcfg.bmin, rcfg.bmax, rcfg.cs, rcfg.ch)) {
        return false;
    }

    const int nverts = static_cast<int>(geom.verts.size() / 3u);
    const int ntris = static_cast<int>(geom.tris.size() / 3u);
    const MutSpan<u8> tri_areas = scratch.AllocSpan<u8>(static_cast<usize>(ntris));
    if (tri_areas.empty()) return false;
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

[[nodiscard]] bool BuildPolyMeshes(rcContext& ctx, const rcConfig& rcfg, rcCompactHeightfield& chf,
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

[[nodiscard]] bool InitDetourNavmesh(const rcPolyMesh& pmesh, const rcPolyMeshDetail& dmesh, const NavMeshConfig& cfg,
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
    return out_nav_query != nullptr && !dtStatusFailed(out_nav_query->init(out_nav_mesh, kNavQueryMaxNodes));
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

bool NavMesh::BuildFromTriangles(Span<const Vec3> vertices, Span<const u32> indices, const NavMeshConfig& cfg) {
    if (!m_impl || !ValidNavBuildInput(vertices, indices, cfg)) return false;

#if defined(ENGINE_HAS_RECAST)
    m_impl->Reset();

    auto scratch = core::memory::Scratch();
    NavBuildGeometry geom{};
    if (!PrepareNavGeometry(scratch.Arena(), vertices, indices, geom)) return false;

    rcContext ctx(false);
    const rcConfig rcfg = MakeRecastConfig(cfg, geom.bmin, geom.bmax);

    CompactHeightfieldPtr chf(nullptr, &rcFreeCompactHeightfield);
    if (!BuildCompactHeightfield(scratch.Arena(), ctx, rcfg, geom, chf)) return false;

    PolyMeshPtr pmesh(nullptr, &rcFreePolyMesh);
    PolyMeshDetailPtr dmesh(nullptr, &rcFreePolyMeshDetail);
    if (!BuildPolyMeshes(ctx, rcfg, *chf, pmesh, dmesh)) return false;

    if (!InitDetourNavmesh(*pmesh, *dmesh, cfg, rcfg, m_impl->nav_mesh, m_impl->nav_query)) {
        m_impl->Reset();
        return false;
    }
    return true;
#else
    compute_vertex_bounds(vertices, m_impl->bounds_min, m_impl->bounds_max);
    m_impl->built = true;
    return true;
#endif
}

} // namespace sim
