#pragma once

#include <engine/sim/physics.hpp>
#include <engine/sim/spatial_hash.hpp>

#include <ankerl/unordered_dense.h>

#if defined(ENGINE_HAS_BOX3D)
  #if defined(__GNUC__) || defined(__clang__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wconversion"
    #pragma GCC diagnostic ignored "-Wsign-conversion"
    #pragma GCC diagnostic ignored "-Wunused-parameter"
  #endif
  #include <box3d/box3d.h>
  #if defined(__GNUC__) || defined(__clang__)
    #pragma GCC diagnostic pop
  #endif
#endif

namespace sim {

inline constexpr f32 kDefaultGravityY = -20.0f;
inline constexpr f32 kMinNormalLen = 1e-6f;
inline constexpr f32 kHalfFactor = 0.5f;
#if defined(ENGINE_HAS_BOX3D)
inline constexpr f32 kMinBoxHalfExtent = 1e-4f;
inline constexpr f32 kMinShapeExtent = 0.01f;
inline constexpr f32 kMinHeightfieldSpan = 1.0f;
inline constexpr int kSolverSubSteps = 4;
#else
inline constexpr f32 kRayDirEps = 1e-8f;
inline constexpr usize kAxisCount = 3u;

struct FallbackBody {
    RigidBodyDesc desc;
    Vec3 position;
    Vec3 velocity{0.0f, 0.0f, 0.0f};
};
#endif

struct PhysicsWorld::Impl {
#if defined(ENGINE_HAS_BOX3D)
    b3WorldId world = b3_nullWorldId;
    ankerl::unordered_dense::map<u32, b3BodyId> bodies;
    ankerl::unordered_dense::map<u32, RigidBodyDesc> rigid_descs;
    std::vector<u32> rigid_body_ids;
    b3BodyId heightfield_body = b3_nullBodyId;
    b3HeightFieldData* heightfield_data = nullptr;

    Impl() {
        b3WorldDef def = b3DefaultWorldDef();
        def.gravity = {0.0f, kDefaultGravityY, 0.0f};
        def.workerCount = 1;
        world = b3CreateWorld(&def);
    }

    ~Impl() {
        if (b3World_IsValid(world)) {
            b3DestroyWorld(world);
        }
        if (heightfield_data != nullptr) {
            b3DestroyHeightField(heightfield_data);
            heightfield_data = nullptr;
        }
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
#else
    ankerl::unordered_dense::map<u32, FallbackBody> bodies;
    std::vector<u32> rigid_body_ids;
#endif

    void EnsureStaticGridBuilt(Span<const StaticCollider> static_boxes);
    void ResolveCharacterBoxes(Span<const StaticCollider> static_boxes, CharacterBody& ch, Vec3 move_delta);
    void ResolveCharacterGroundBoxes(Span<const StaticCollider> static_boxes, CharacterBody& ch);
#if defined(ENGINE_HAS_BOX3D)
    void CreateBox3dRigidBody(u32 id, const RigidBodyDesc& desc);
#endif
    void SnapshotRigidBodies(std::vector<RigidBodySnapshot>& out) const;
    void RestoreRigidBodies(Span<const RigidBodySnapshot> snaps, u32& next_box_id);
    void HashRigidBodies(u64& hash) const noexcept;

    static constexpr usize kBroadphaseThreshold = 16u;
    static constexpr usize kInputMapThreshold = 8u;

    SpatialHashGrid static_grid{kDefaultSpatialCellSize};
    std::vector<usize> large_static_indices;
    std::vector<u64> query_ids;
    std::vector<usize> candidate_indices;
    ankerl::unordered_dense::map<u32, CharacterInput> input_map;
    bool static_grid_dirty = true;
};

#if !defined(ENGINE_HAS_BOX3D)
void StepFallbackBodies(ankerl::unordered_dense::map<u32, FallbackBody>& bodies, f32 dt) noexcept;
#endif

[[nodiscard]] CharacterInput FindCharacterInput(u32 char_id,
                                                Span<const std::pair<u32, CharacterInput>> inputs) noexcept;
void ResolveCharacterGroundBoxes(CharacterBody& ch, Span<const StaticCollider> static_boxes) noexcept;
void ResolveCharacterHeightfield(CharacterBody& ch, const Heightfield& heightfield, f32 dt) noexcept;

} // namespace sim
