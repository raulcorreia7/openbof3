#pragma once

#include <engine/vfx/particles.hpp>
#include <engine/vfx/surfaces.hpp>
#include <engine/vfx/types.hpp>

#include <array>
#include <vector>

namespace vfx {

inline constexpr usize kMaxActorCapsules = 8u;
inline constexpr usize kMaxHeroSdfs = 4u;
inline constexpr u32 kDefaultMaxSubsteps = 8u;
inline constexpr u16 kPunctualCooldownTicks = 6u; // 0.10 s at 60 Hz
inline constexpr f32 kObliqueRejectCos = 0.25f;
inline constexpr f32 kReceiverDepthBreakRatio = 0.024f;
inline constexpr u8 kDisocclusionTicks = 3u;

// 4 B per cell occupancy and material metadata.
struct CellCollider {
    u8 surface_id = 0u;
    u8 flags = 0u;
    u8 riser_height = 0u;
    u8 solid_height = 0u;
};
static_assert(sizeof(CellCollider) == 4u);

struct ActorCapsule {
    FVec3 foot{};
    f32 radius = 0.4f;
    f32 height = 1.6f;
    SurfaceId surface = SurfaceId::DirtGrass;
    u8 active = 0u;
};

struct WaterPlane {
    f32 height = 0.0f;
    f32 min_x = 0.0f;
    f32 max_x = 0.0f;
    f32 min_z = 0.0f;
    f32 max_z = 0.0f;
    SurfaceId surface = SurfaceId::Water;
    u8 active = 0u;
};

struct SdfVolume {
    FVec3 origin{};
    f32 voxel_size = 0.1f;
    u16 dim_x = 0u;
    u16 dim_y = 0u;
    u16 dim_z = 0u;
    u16 active = 0u;
    const f32* distances = nullptr;
};

struct CollisionEvent {
    u32 slot = 0u;
    FVec3 pos{};
    FVec3 normal{0.0f, 1.0f, 0.0f};
    FVec3 incoming_vel{};
    SurfaceId surface = SurfaceId::Stone;
    bool water_crossing = false;
    bool punctual = false;
    bool from_depth = false;
};

struct CollisionConfig {
    f32 cell_size = 1.0f;
    f32 height_scale = 1.0f;
    u32 max_substeps = kDefaultMaxSubsteps;
    f32 tau_surface = 0.25f;
    f32 min_riser_height = 0.25f;
    bool allow_depth_supplement = false;
    bool allow_hero_sdf = false;
};

class HeightfieldMap final : public SceneQuery {
public:
    void Init(u32 width, u32 height, f32 cell_size = 1.0f, FVec3 origin = {}) noexcept;
    void SetCornerHeight(u32 vx, u32 vz, f32 y) noexcept;
    void SetCell(u32 cx, u32 cz, CellCollider cell) noexcept;
    [[nodiscard]] CellCollider GetCell(u32 cx, u32 cz) const noexcept;
    [[nodiscard]] SurfaceHit SampleGround(f32 x, f32 z) const noexcept override;
    [[nodiscard]] bool IsSegmentOccluded(FVec3 a, FVec3 b, u32 max_taps) const noexcept override;

    [[nodiscard]] u32 Width() const noexcept { return m_width; }
    [[nodiscard]] u32 Height() const noexcept { return m_height; }
    [[nodiscard]] f32 CellSize() const noexcept { return m_cell_size; }

private:
    [[nodiscard]] f32 CornerHeight(u32 vx, u32 vz) const noexcept;

    u32 m_width = 0u;
    u32 m_height = 0u;
    f32 m_cell_size = 1.0f;
    FVec3 m_origin{};
    std::vector<f32> m_heights{};
    std::vector<CellCollider> m_cells{};
};

class CollisionSolver {
public:
    void SetConfig(const CollisionConfig& cfg) noexcept { m_cfg = cfg; }
    void ClearDynamic() noexcept;
    bool SetActorCapsule(usize index, const ActorCapsule& capsule) noexcept;
    void SetWaterPlane(const WaterPlane& plane) noexcept { m_water = plane; }
    bool SetHeroSdf(usize index, const SdfVolume& volume) noexcept;

    usize Solve(ParticlePool& pool, const SceneQuery& scene, const SurfaceMatrix& surfaces,
                std::span<CollisionEvent> out_events, f32 dt_sec = kFixedDtSec) noexcept;

    [[nodiscard]] bool CheckDepthCrossing(FVec3 prev_pos, FVec3 next_pos, const SceneQuery& scene,
                                          SurfaceHit& out_hit) const noexcept;

private:
    CollisionConfig m_cfg{};
    std::array<ActorCapsule, kMaxActorCapsules> m_capsules{};
    WaterPlane m_water{};
    std::array<SdfVolume, kMaxHeroSdfs> m_sdfs{};
};

} // namespace vfx
