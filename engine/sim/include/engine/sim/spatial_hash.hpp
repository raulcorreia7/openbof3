#pragma once

// Zero-allocation steady-state 3D spatial hash grid broadphase and DDA raycast queries.

#include <engine/base/bounds.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/entity.hpp>
#include <vector>

namespace sim {

inline constexpr core::f32 kDefaultSpatialCellSize = 4.0f;
inline constexpr core::u64 kSpatialHashPrimeX = 73856093ULL;
inline constexpr core::u64 kSpatialHashPrimeY = 19349663ULL;
inline constexpr core::u64 kSpatialHashPrimeZ = 83492791ULL;
inline constexpr core::u32 kSpatialRayMaxSteps = 65536u;

struct SpatialRayHit {
    entt::entity entity = entt::null;
    core::f32 distance = 0.0f;

    constexpr bool operator==(const SpatialRayHit&) const noexcept = default;
};

class SpatialHashGrid {
public:
    explicit SpatialHashGrid(core::f32 cell_size = kDefaultSpatialCellSize) noexcept;

    [[nodiscard]] core::f32 CellSize() const noexcept { return m_cell_size; }

    void insert(entt::entity entity, const core::Bounds& bounds);
    void Update(entt::entity entity, const core::Bounds& bounds);
    void Remove(entt::entity entity);

    [[nodiscard]] bool contains(entt::entity entity) const noexcept { return m_entity_to_slot.contains(entity); }
    [[nodiscard]] core::usize EntityCount() const noexcept { return m_entity_to_slot.size(); }
    [[nodiscard]] core::usize CellCount() const noexcept { return m_cells.size(); }

    void clear() noexcept;

    // Steady-state queries perform zero heap allocations once `out` has sufficient capacity.
    void QueryAabb(const core::Bounds& box, std::vector<entt::entity>& out) const;
    void QuerySphere(const core::Sphere& sphere, std::vector<entt::entity>& out) const;

    // Traverses occupied cells with 3D Amanatides-Woo DDA and verifies exact ray-AABB hits.
    // Normalizes ray.dir; max_distance and returned hit distances are in world units, sorted ascending.
    void Raycast(const core::Ray& ray, core::f32 max_distance, std::vector<SpatialRayHit>& out) const;

private:
    struct CellHash {
        [[nodiscard]] constexpr core::u64 operator()(const core::IVec3& c) const noexcept {
            const auto x = static_cast<core::u64>(static_cast<core::u32>(c.x));
            const auto y = static_cast<core::u64>(static_cast<core::u32>(c.y));
            const auto z = static_cast<core::u64>(static_cast<core::u32>(c.z));
            return (x * kSpatialHashPrimeX) ^ (y * kSpatialHashPrimeY) ^ (z * kSpatialHashPrimeZ);
        }
    };

    struct Entry {
        entt::entity entity = entt::null;
        core::Bounds bounds{};
        core::IVec3 min_cell{0};
        core::IVec3 max_cell{0};
        mutable core::u64 query_stamp = 0u;
    };

    using CellMap = ankerl::unordered_dense::map<core::IVec3, std::vector<core::usize>, CellHash>;
    using EntityMap = ankerl::unordered_dense::map<entt::entity, core::usize>;

    [[nodiscard]] core::IVec3 WorldToCell(core::Vec3 p) const noexcept;
    [[nodiscard]] core::u64 NextQueryStamp() const noexcept;
    void LinkSlot(core::usize slot, const core::IVec3& min_c, const core::IVec3& max_c);
    void UnlinkSlot(core::usize slot, const core::IVec3& min_c, const core::IVec3& max_c);

    core::f32 m_cell_size = kDefaultSpatialCellSize;
    CellMap m_cells;
    EntityMap m_entity_to_slot;
    std::vector<Entry> m_entries;
    std::vector<core::usize> m_free_slots;
    core::IVec3 m_occupied_min_cell{0};
    core::IVec3 m_occupied_max_cell{0};
    bool m_has_occupied_bounds = false;
    mutable core::u64 m_query_stamp = 0u;
};

} // namespace sim
