#pragma once

// Caller-agnostic 3D navigation mesh & pathfinding seam (nav).
// Backend implementation (Recast & Detour or fallback) is isolated strictly inside nav.cpp.

#include <engine/base/math.hpp>

#include <memory>
#include <vector>

namespace sim {

using namespace core;

struct NavMeshConfig {
    f32 cell_size = 0.3f;
    f32 cell_height = 0.2f;
    f32 agent_height = 2.0f;
    f32 agent_radius = 0.4f;
    f32 agent_max_climb = 0.5f;
    f32 agent_max_slope_deg = 45.0f;
};

struct NavPath {
    bool found = false;
    std::vector<Vec3> waypoints;
};

class NavMesh {
public:
    NavMesh();
    ~NavMesh();

    NavMesh(const NavMesh&) = delete;
    NavMesh& operator=(const NavMesh&) = delete;
    NavMesh(NavMesh&&) noexcept;
    NavMesh& operator=(NavMesh&&) noexcept;

    [[nodiscard]] static cstr BackendName() noexcept;

    // Builds a navigable mesh from world-space triangles (indices.size() % 3 == 0).
    [[nodiscard]] bool BuildFromTriangles(Span<const Vec3> vertices, Span<const u32> indices,
                                          const NavMeshConfig& cfg = {});
    [[nodiscard]] bool Valid() const noexcept;

    // Finds the closest navigable point within half_extents around `position`.
    [[nodiscard]] Opt<Vec3> FindNearestPoint(Vec3 position, Vec3 half_extents = {2.0f, 4.0f, 2.0f}) const;

    // Finds a straight-line corridor path from `start` to `end`.
    [[nodiscard]] NavPath FindPath(Vec3 start, Vec3 end, Vec3 half_extents = {2.0f, 4.0f, 2.0f}) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace sim
