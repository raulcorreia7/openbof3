#pragma once

// Caller-agnostic 3D physics interface (engine::physics):
//   - Deterministic swept-capsule CharacterController + heightfield terrain collision
//   - 3D rigid bodies (static/kinematic/dynamic spheres, capsules, boxes)
//   - Raycast and AABB overlap queries
//   - Bit-exact snapshot/restore
// Backend implementation (Box3D or fallback) is strictly hidden inside physics.cpp.

#include <engine/core/types.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace engine::physics {

using namespace engine::types;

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

    [[nodiscard]] bool valid() const noexcept {
        return width >= 2 && depth >= 2 && cell_size > 0.0f && heights.size() == static_cast<usize>(width) * depth;
    }
    [[nodiscard]] f32 sample_height(f32 x, f32 z) const noexcept;
    [[nodiscard]] Vec3 sample_normal(f32 x, f32 z) const noexcept;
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

struct CharacterBody {
    u32 id = 0;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 velocity{0.0f, 0.0f, 0.0f};
    f32 radius = 0.4f;
    f32 half_height = 0.9f;
    f32 max_slope_cos = 0.70710678f;
    f32 step_height = 0.45f;
    f32 gravity = -20.0f;
    bool grounded = false;
};

struct CharacterInput {
    Vec3 wish_velocity{0.0f, 0.0f, 0.0f};
    bool jump = false;
    f32 jump_speed = 8.0f;
};

struct PhysicsSnapshot {
    std::vector<CharacterBody> characters;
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

    [[nodiscard]] static cstr backend_name() noexcept;

    void set_heightfield(Heightfield hf);
    [[nodiscard]] u32 add_static_box(const Aabb& bounds, u32 layer = 1);
    [[nodiscard]] u32 create_rigid_body(const RigidBodyDesc& desc);
    [[nodiscard]] Opt<Vec3> body_position(u32 body_id) const noexcept;

    [[nodiscard]] u32 create_character(const CharacterBody& initial);
    [[nodiscard]] CharacterBody* character(u32 id) noexcept;
    [[nodiscard]] const CharacterBody* character(u32 id) const noexcept;

    [[nodiscard]] RayHit raycast(Vec3 origin, Vec3 direction, f32 max_distance) const;
    [[nodiscard]] std::vector<u32> overlap_aabb(const Aabb& query) const;

    void step(f32 dt, Span<const std::pair<u32, CharacterInput>> inputs = {});

    [[nodiscard]] PhysicsSnapshot snapshot() const;
    void restore(const PhysicsSnapshot& snap);

    [[nodiscard]] u64 tick_index() const noexcept { return tick_index_; }
    [[nodiscard]] u64 state_hash() const noexcept;

private:
    struct Impl;

    void resolve_character_boxes(CharacterBody& ch, Vec3 move_delta) const noexcept;

    std::unique_ptr<Impl> impl_;
    Heightfield heightfield_{};
    std::vector<StaticCollider> static_boxes_;
    std::vector<CharacterBody> characters_;
    u32 next_box_id_ = 1;
    u32 next_char_id_ = 1;
    u64 tick_index_ = 0;
};

} // namespace engine::physics

namespace engine::sim {
using namespace engine::physics;
} // namespace engine::sim
