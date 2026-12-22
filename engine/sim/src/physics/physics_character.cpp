#include "physics_internal.hpp"

#include <algorithm>
#include <cmath>

namespace physics {

namespace {

constexpr f32 kMinPenetrationDistSq = 1e-8f;
constexpr f32 kGroundSnapMargin = 0.5f;
constexpr f32 kSlopeSlideFactor = 2.0f;

[[nodiscard]] bool capsule_horizontal_overlaps_aabb(const CharacterBody& ch, const Vec3& pos,
                                                    const Aabb& box) noexcept {
    const f32 cx = std::clamp(pos.x, box.min.x, box.max.x);
    const f32 cz = std::clamp(pos.z, box.min.z, box.max.z);
    const f32 dx = pos.x - cx;
    const f32 dz = pos.z - cz;
    return (dx * dx + dz * dz) < (ch.radius * ch.radius);
}

[[nodiscard]] bool capsule_overlaps_aabb(const CharacterBody& ch, const Vec3& pos, const Aabb& box) noexcept {
    const f32 feet_y = pos.y - ch.half_height;
    const f32 head_y = pos.y + ch.half_height;
    if (head_y <= box.min.y || feet_y >= box.max.y) return false;
    return capsule_horizontal_overlaps_aabb(ch, pos, box);
}

} // namespace

u32 PhysicsWorld::create_character(const CharacterBody& initial) {
    CharacterBody ch = initial;
    ch.id = next_char_id_++;
    characters_.push_back(ch);
    return ch.id;
}

CharacterBody* PhysicsWorld::character(u32 id) noexcept {
    for (CharacterBody& ch : characters_) {
        if (ch.id == id) return &ch;
    }
    return nullptr;
}

const CharacterBody* PhysicsWorld::character(u32 id) const noexcept {
    for (const CharacterBody& ch : characters_) {
        if (ch.id == id) return &ch;
    }
    return nullptr;
}

void PhysicsWorld::resolve_character_boxes(CharacterBody& ch, Vec3 move_delta) const noexcept {
    Vec3 target = ch.position + Vec3{move_delta.x, 0.0f, move_delta.z};

    for (const StaticCollider& col : static_boxes_) {
        if (!capsule_overlaps_aabb(ch, target, col.bounds)) continue;

        const f32 feet_y = target.y - ch.half_height;
        const f32 step_rise = col.bounds.max.y - feet_y;
        if (step_rise > 0.0f && step_rise <= ch.step_height) {
            Vec3 stepped = target;
            stepped.y = col.bounds.max.y + ch.half_height;
            if (!capsule_overlaps_aabb(ch, stepped, col.bounds)) {
                target = stepped;
                ch.grounded = true;
                continue;
            }
        }

        const f32 cx = std::clamp(target.x, col.bounds.min.x, col.bounds.max.x);
        const f32 cz = std::clamp(target.z, col.bounds.min.z, col.bounds.max.z);
        const f32 dx = target.x - cx;
        const f32 dz = target.z - cz;
        const f32 dist_sq = dx * dx + dz * dz;
        if (dist_sq > kMinPenetrationDistSq) {
            const f32 dist = std::sqrt(dist_sq);
            const f32 push = ch.radius - dist;
            const f32 nx = dx / dist;
            const f32 nz = dz / dist;
            target.x += nx * push;
            target.z += nz * push;
            const f32 vn = ch.velocity.x * nx + ch.velocity.z * nz;
            if (vn < 0.0f) {
                ch.velocity.x -= vn * nx;
                ch.velocity.z -= vn * nz;
            }
        } else {
            const f32 pen_left = std::abs(target.x - col.bounds.min.x);
            const f32 pen_right = std::abs(col.bounds.max.x - target.x);
            const f32 pen_back = std::abs(target.z - col.bounds.min.z);
            const f32 pen_front = std::abs(col.bounds.max.z - target.z);
            const f32 m = std::min({pen_left, pen_right, pen_back, pen_front});
            if (m == pen_left) {
                target.x = col.bounds.min.x - ch.radius;
                ch.velocity.x = 0.0f;
            } else if (m == pen_right) {
                target.x = col.bounds.max.x + ch.radius;
                ch.velocity.x = 0.0f;
            } else if (m == pen_back) {
                target.z = col.bounds.min.z - ch.radius;
                ch.velocity.z = 0.0f;
            } else {
                target.z = col.bounds.max.z + ch.radius;
                ch.velocity.z = 0.0f;
            }
        }
    }

    ch.position = target;
}

CharacterInput find_character_input(u32 char_id, Span<const std::pair<u32, CharacterInput>> inputs) noexcept {
    for (const auto& [cid, ci] : inputs) {
        if (cid == char_id) return ci;
    }
    return CharacterInput{};
}

void resolve_character_ground_boxes(CharacterBody& ch, Span<const StaticCollider> static_boxes) noexcept {
    for (const StaticCollider& col : static_boxes) {
        if (capsule_horizontal_overlaps_aabb(ch, ch.position, col.bounds)) {
            const f32 feet_y = ch.position.y - ch.half_height;
            if (feet_y <= col.bounds.max.y && feet_y >= col.bounds.max.y - ch.step_height - kGroundSnapMargin &&
                ch.velocity.y <= 0.0f) {
                ch.position.y = col.bounds.max.y + ch.half_height;
                ch.velocity.y = 0.0f;
                ch.grounded = true;
            }
        }
    }
}

void resolve_character_heightfield(CharacterBody& ch, const Heightfield& heightfield, f32 dt) noexcept {
    if (!heightfield.valid()) return;
    const f32 ground_y = heightfield.sample_height(ch.position.x, ch.position.z);
    const f32 min_center_y = ground_y + ch.half_height;
    if (ch.position.y > min_center_y) return;

    const Vec3 normal = heightfield.sample_normal(ch.position.x, ch.position.z);
    ch.position.y = min_center_y;
    if (normal.y >= ch.max_slope_cos) {
        ch.velocity.y = std::max(ch.velocity.y, 0.0f);
        ch.grounded = true;
    } else {
        const f32 slide = std::abs(ch.gravity) * dt * dt * kSlopeSlideFactor;
        ch.position.x += normal.x * slide;
        ch.position.z += normal.z * slide;
        ch.velocity.y = 0.0f;
        ch.grounded = false;
    }
}

} // namespace physics
