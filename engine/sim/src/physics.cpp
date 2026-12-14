#include <engine/sim/physics.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace engine::sim {

namespace {

constexpr void fnv_mix_bytes(u64& h, const void* ptr, usize len) noexcept {
    const auto* bytes = static_cast<const u8*>(ptr);
    for (usize i = 0; i < len; ++i) {
        h ^= bytes[i];
        h *= 1099511628211ULL;
    }
}

[[nodiscard]] bool capsule_overlaps_aabb(const CharacterBody& ch, const Vec3& pos, const Aabb& box) noexcept {
    const f32 feet_y = pos.y - ch.half_height;
    const f32 head_y = pos.y + ch.half_height;
    if (head_y <= box.min.y || feet_y >= box.max.y) return false;

    const f32 cx = std::clamp(pos.x, box.min.x, box.max.x);
    const f32 cz = std::clamp(pos.z, box.min.z, box.max.z);
    const f32 dx = pos.x - cx;
    const f32 dz = pos.z - cz;
    return (dx * dx + dz * dz) < (ch.radius * ch.radius);
}

} // namespace

f32 Heightfield::sample_height(f32 x, f32 z) const noexcept {
    if (!valid()) return 0.0f;
    const f32 gx = std::clamp((x - origin.x) / cell_size, 0.0f, static_cast<f32>(width - 1u));
    const f32 gz = std::clamp((z - origin.z) / cell_size, 0.0f, static_cast<f32>(depth - 1u));

    const u32 x0 = static_cast<u32>(gx);
    const u32 z0 = static_cast<u32>(gz);
    const u32 x1 = std::min(x0 + 1u, width - 1u);
    const u32 z1 = std::min(z0 + 1u, depth - 1u);

    const f32 tx = gx - static_cast<f32>(x0);
    const f32 tz = gz - static_cast<f32>(z0);

    const f32 h00 = heights[static_cast<usize>(z0) * width + x0];
    const f32 h10 = heights[static_cast<usize>(z0) * width + x1];
    const f32 h01 = heights[static_cast<usize>(z1) * width + x0];
    const f32 h11 = heights[static_cast<usize>(z1) * width + x1];

    const f32 hx0 = h00 + (h10 - h00) * tx;
    const f32 hx1 = h01 + (h11 - h01) * tx;
    return origin.y + hx0 + (hx1 - hx0) * tz;
}

Vec3 Heightfield::sample_normal(f32 x, f32 z) const noexcept {
    if (!valid()) return Vec3{0.0f, 1.0f, 0.0f};
    const f32 eps = cell_size * 0.5f;
    const f32 h_l = sample_height(x - eps, z);
    const f32 h_r = sample_height(x + eps, z);
    const f32 h_d = sample_height(x, z - eps);
    const f32 h_u = sample_height(x, z + eps);

    const Vec3 n{h_l - h_r, 2.0f * eps, h_d - h_u};
    const f32 len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return len > 1e-6f ? (n / len) : Vec3{0.0f, 1.0f, 0.0f};
}

void PhysicsWorld::set_heightfield(Heightfield hf) {
    heightfield_ = std::move(hf);
}

u32 PhysicsWorld::add_static_box(const Aabb& bounds, u32 layer) {
    const u32 id = next_box_id_++;
    static_boxes_.push_back(StaticCollider{id, bounds, layer});
    return id;
}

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

        // Check if obstacle is a climbable step within step_height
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

        // Otherwise wall-slide along closest horizontal face
        const f32 cx = std::clamp(target.x, col.bounds.min.x, col.bounds.max.x);
        const f32 cz = std::clamp(target.z, col.bounds.min.z, col.bounds.max.z);
        f32 dx = target.x - cx;
        f32 dz = target.z - cz;
        const f32 dist_sq = dx * dx + dz * dz;
        if (dist_sq > 1e-8f) {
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
            // Center inside AABB XZ footprint: push out along minimum penetration axis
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

void PhysicsWorld::step(f32 dt, Span<const std::pair<u32, CharacterInput>> inputs) {
    if (dt <= 0.0f) return;

    for (CharacterBody& ch : characters_) {
        CharacterInput in{};
        for (const auto& [cid, ci] : inputs) {
            if (cid == ch.id) {
                in = ci;
                break;
            }
        }

        ch.velocity.x = in.wish_velocity.x;
        ch.velocity.z = in.wish_velocity.z;

        if (ch.grounded && in.jump) {
            ch.velocity.y = in.jump_speed;
            ch.grounded = false;
        } else {
            ch.velocity.y += ch.gravity * dt;
        }

        // Horizontal swept move with step-up & wall-slide
        resolve_character_boxes(ch, Vec3{ch.velocity.x * dt, 0.0f, ch.velocity.z * dt});

        // Vertical integration
        ch.position.y += ch.velocity.y * dt;
        ch.grounded = false;

        // Check standing on top of any static box
        for (const StaticCollider& col : static_boxes_) {
            const f32 cx = std::clamp(ch.position.x, col.bounds.min.x, col.bounds.max.x);
            const f32 cz = std::clamp(ch.position.z, col.bounds.min.z, col.bounds.max.z);
            const f32 dx = ch.position.x - cx;
            const f32 dz = ch.position.z - cz;
            if ((dx * dx + dz * dz) < (ch.radius * ch.radius)) {
                const f32 feet_y = ch.position.y - ch.half_height;
                if (feet_y <= col.bounds.max.y && feet_y >= col.bounds.max.y - ch.step_height - 0.5f &&
                    ch.velocity.y <= 0.0f) {
                    ch.position.y = col.bounds.max.y + ch.half_height;
                    ch.velocity.y = 0.0f;
                    ch.grounded = true;
                }
            }
        }

        // Heightfield ground & slope slide
        if (heightfield_.valid()) {
            const f32 ground_y = heightfield_.sample_height(ch.position.x, ch.position.z);
            const f32 min_center_y = ground_y + ch.half_height;
            if (ch.position.y <= min_center_y) {
                const Vec3 normal = heightfield_.sample_normal(ch.position.x, ch.position.z);
                ch.position.y = min_center_y;
                if (normal.y >= ch.max_slope_cos) {
                    if (ch.velocity.y < 0.0f) ch.velocity.y = 0.0f;
                    ch.grounded = true;
                } else {
                    // Steep slope: slide downhill deterministically
                    ch.position.x += normal.x * (std::abs(ch.gravity) * dt * dt * 2.0f);
                    ch.position.z += normal.z * (std::abs(ch.gravity) * dt * dt * 2.0f);
                    ch.velocity.y = 0.0f;
                    ch.grounded = false;
                }
            }
        }
    }

    ++tick_index_;
}

PhysicsSnapshot PhysicsWorld::snapshot() const {
    return PhysicsSnapshot{characters_, tick_index_};
}

void PhysicsWorld::restore(const PhysicsSnapshot& snap) {
    characters_ = snap.characters;
    tick_index_ = snap.tick_index;
}

u64 PhysicsWorld::state_hash() const noexcept {
    u64 h = 14695981039346656037ULL;
    fnv_mix_bytes(h, &tick_index_, sizeof(tick_index_));
    for (const CharacterBody& ch : characters_) {
        fnv_mix_bytes(h, &ch.id, sizeof(ch.id));
        fnv_mix_bytes(h, &ch.position, sizeof(ch.position));
        fnv_mix_bytes(h, &ch.velocity, sizeof(ch.velocity));
        const u8 g = ch.grounded ? 1u : 0u;
        fnv_mix_bytes(h, &g, 1);
    }
    return h;
}

} // namespace engine::sim
