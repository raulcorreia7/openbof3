#pragma once

// Caller-agnostic 3D physics interface (physics):
//   - Deterministic swept-capsule CharacterController + heightfield terrain collision
//   - 3D rigid bodies (static/kinematic/dynamic spheres, capsules, boxes)
//   - Raycast and AABB overlap queries
//   - Bit-exact snapshot/restore
// Backend implementation (Box3D or fallback) is strictly hidden inside physics.cpp.

#include <engine/core/math/vector.hpp>
#include <engine/core/types.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace sim {

using core::cstr;
using core::f32;
using core::Opt;
using core::Span;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec3;

struct Aabb {
    Vec3 min{0.0f, 0.0f, 0.0f};
    Vec3 max{0.0f, 0.0f, 0.0f};
};

struct Heightfield {
    u32 width = 0;
    u32 depth = 0;
    f32 cell_size = 1.0f;
    Vec3 origin{0.0f, 0.0f, 0.0f};
    std::vector<f32> heights;

    [[nodiscard]] bool Valid() const noexcept {
        return width >= 2 && depth >= 2 && cell_size > 0.0f && heights.size() == static_cast<usize>(width) * depth;
    }
    [[nodiscard]] f32 SampleHeight(f32 x, f32 z) const noexcept;
    [[nodiscard]] Vec3 SampleNormal(f32 x, f32 z) const noexcept;
};

struct StaticCollider {
    u32 id = 0;
    Aabb bounds{};
    u32 layer = 1;
};

enum class BodyKind : u8 {
    Static = 0,
    Kinematic,
    Dynamic,
};

enum class ShapeKind : u8 {
    Box = 0,
    Sphere,
    Capsule,
};

struct RigidBodyDesc {
    BodyKind kind = BodyKind::Dynamic;
    ShapeKind shape = ShapeKind::Sphere;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 half_extents{0.5f, 0.5f, 0.5f}; // Box
    f32 radius = 0.5f;                   // Sphere / Capsule
    f32 half_height = 0.5f;              // Capsule
    f32 density = 1.0f;
    u32 layer = 1;
};

struct RayHit {
    bool hit = false;
    u32 body_id = 0;
    f32 fraction = 1.0f;
    Vec3 point{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
};

inline constexpr f32 kDefaultCharacterRadius = 0.4f;
inline constexpr f32 kDefaultCharacterHalfHeight = 0.9f;
inline constexpr f32 kDefaultMaxSlopeCos = 0.70710678f;
inline constexpr f32 kDefaultStepHeight = 0.45f;
inline constexpr f32 kDefaultGravity = -20.0f;

struct CharacterBody {
    u32 id = 0;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 velocity{0.0f, 0.0f, 0.0f};
    f32 radius = kDefaultCharacterRadius;
    f32 half_height = kDefaultCharacterHalfHeight;
    f32 max_slope_cos = kDefaultMaxSlopeCos;
    f32 step_height = kDefaultStepHeight;
    f32 gravity = kDefaultGravity;
    bool grounded = false;
};

struct CharacterInput {
    Vec3 wish_velocity{0.0f, 0.0f, 0.0f};
    bool jump = false;
    f32 jump_speed = 8.0f;
};

struct RigidBodySnapshot {
    u32 id = 0;
    RigidBodyDesc desc{};
    Vec3 position{0.0f, 0.0f, 0.0f};
    core::Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    Vec3 linear_velocity{0.0f, 0.0f, 0.0f};
    Vec3 angular_velocity{0.0f, 0.0f, 0.0f};
    bool awake = true;
};

struct PhysicsSnapshot {
    std::vector<CharacterBody> characters;
    std::vector<RigidBodySnapshot> rigid_bodies;
    u64 tick_index = 0;
};

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    PhysicsWorld(PhysicsWorld&&) noexcept;
    PhysicsWorld& operator=(PhysicsWorld&&) noexcept;

    [[nodiscard]] static cstr BackendName() noexcept;

    void SetHeightfield(Heightfield hf);
    [[nodiscard]] u32 AddStaticBox(const Aabb& bounds, u32 layer = 1);
    [[nodiscard]] u32 CreateRigidBody(const RigidBodyDesc& desc);
    [[nodiscard]] Opt<Vec3> BodyPosition(u32 body_id) const noexcept;

    [[nodiscard]] u32 CreateCharacter(const CharacterBody& initial);
    [[nodiscard]] CharacterBody* Character(u32 id) noexcept;
    [[nodiscard]] const CharacterBody* Character(u32 id) const noexcept;

    [[nodiscard]] RayHit Raycast(Vec3 origin, Vec3 direction, f32 max_distance) const;
    [[nodiscard]] std::vector<u32> OverlapAabb(const Aabb& query) const;

    void Step(f32 dt, Span<const std::pair<u32, CharacterInput>> inputs = {});

    [[nodiscard]] PhysicsSnapshot Snapshot() const;
    void Restore(const PhysicsSnapshot& snap);

    [[nodiscard]] u64 TickIndex() const noexcept { return m_tick_index; }
    [[nodiscard]] u64 StateHash() const noexcept;

private:
    struct Impl;

    void ResolveCharacterBoxes(CharacterBody& ch, Vec3 move_delta) const noexcept;

    std::unique_ptr<Impl> m_impl;
    Heightfield m_heightfield{};
    std::vector<StaticCollider> m_static_boxes;
    std::vector<CharacterBody> m_characters;
    u32 m_next_box_id = 1;
    u32 m_next_char_id = 1;
    u64 m_tick_index = 0;
};

} // namespace sim
