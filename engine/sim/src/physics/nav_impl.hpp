#pragma once

#include <engine/sim/nav.hpp>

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

namespace nav {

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

} // namespace nav
