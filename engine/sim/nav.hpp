#pragma once

// Caller-agnostic 3D navigation mesh & pathfinding seam (nav).
// Backend implementation (Recast & Detour or fallback) is isolated strictly inside nav.cpp.

#include <engine/core/math.hpp>

#include <memory>
#include <vector>

namespace sim {

using core::cstr;
using core::f32;
using core::Opt;
using core::Span;
using core::u32;
using core::Vec3;

inline constexpr f32 kDefaultNavCellSize = 0.3f;
inline constexpr f32 kDefaultNavCellHeight = 0.2f;
inline constexpr f32 kDefaultNavAgentRadius = 0.4f;
inline constexpr f32 kDefaultNavAgentMaxSlopeDeg = 45.0f;
inline constexpr Vec3 kDefaultNavQueryHalfExtents{2.0f, 4.0f, 2.0f};

struct NavMeshConfig {
    f32 cell_size = kDefaultNavCellSize;
    f32 cell_height = kDefaultNavCellHeight;
    f32 agent_height = 2.0f;
    f32 agent_radius = kDefaultNavAgentRadius;
    f32 agent_max_climb = 0.5f;
    f32 agent_max_slope_deg = kDefaultNavAgentMaxSlopeDeg;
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
    [[nodiscard]] Opt<Vec3> FindNearestPoint(Vec3 position, Vec3 half_extents = kDefaultNavQueryHalfExtents) const;

    // Finds a straight-line corridor path from `start` to `end`.
    [[nodiscard]] NavPath FindPath(Vec3 start, Vec3 end, Vec3 half_extents = kDefaultNavQueryHalfExtents) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace sim
