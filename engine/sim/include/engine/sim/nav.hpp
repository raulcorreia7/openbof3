#pragma once

// Caller-agnostic 3D navigation mesh & pathfinding seam (engine::nav).
// Backend implementation (Recast & Detour or fallback) is isolated strictly inside nav.cpp.

#include <engine/core/types.hpp>

#include <memory>
#include <vector>

namespace engine::nav {

using namespace engine::types;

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

    [[nodiscard]] static cstr backend_name() noexcept;

    // Builds a navigable mesh from world-space triangles (indices.size() % 3 == 0).
    [[nodiscard]] bool build_from_triangles(Span<const Vec3> vertices, Span<const u32> indices,
                                            const NavMeshConfig& cfg = {});
    [[nodiscard]] bool valid() const noexcept;

    // Finds the closest navigable point within half_extents around `position`.
    [[nodiscard]] Opt<Vec3> find_nearest_point(Vec3 position, Vec3 half_extents = {2.0f, 4.0f, 2.0f}) const;

    // Finds a straight-line corridor path from `start` to `end`.
    [[nodiscard]] NavPath find_path(Vec3 start, Vec3 end, Vec3 half_extents = {2.0f, 4.0f, 2.0f}) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace engine::nav
