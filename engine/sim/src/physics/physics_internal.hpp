#pragma once

#include <engine/sim/physics.hpp>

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

namespace physics {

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
#endif
};

#if !defined(ENGINE_HAS_BOX3D)
void step_fallback_bodies(ankerl::unordered_dense::map<u32, FallbackBody>& bodies, f32 dt) noexcept;
#endif

[[nodiscard]] CharacterInput find_character_input(u32 char_id,
                                                  Span<const std::pair<u32, CharacterInput>> inputs) noexcept;
void resolve_character_ground_boxes(CharacterBody& ch, Span<const StaticCollider> static_boxes) noexcept;
void resolve_character_heightfield(CharacterBody& ch, const Heightfield& heightfield, f32 dt) noexcept;

} // namespace physics
