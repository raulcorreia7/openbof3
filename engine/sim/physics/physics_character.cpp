#include "physics_internal.hpp"

#include <algorithm>
#include <cmath>

namespace sim {

namespace {

constexpr f32 kMinPenetrationDistSq = 1e-8f;
constexpr f32 kGroundSnapMargin = 0.5f;
constexpr f32 kSlopeSlideFactor = 2.0f;
constexpr f32 kBroadphasePad = 1e-3f;
constexpr u64 kMaxGridCellsPerBox = 64u;

[[nodiscard]] bool IsFiniteVec3(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] bool FitsInSpatialGrid(const Aabb& box) noexcept {
    if (!IsFiniteVec3(box.min) || !IsFiniteVec3(box.max) || box.min.x > box.max.x || box.min.y > box.max.y ||
        box.min.z > box.max.z) {
        return false;
    }
    const f64 cs = static_cast<f64>(kDefaultSpatialCellSize);
    const f64 sx = std::floor(static_cast<f64>(box.max.x) / cs) - std::floor(static_cast<f64>(box.min.x) / cs) + 1.0;
    const f64 sy = std::floor(static_cast<f64>(box.max.y) / cs) - std::floor(static_cast<f64>(box.min.y) / cs) + 1.0;
    const f64 sz = std::floor(static_cast<f64>(box.max.z) / cs) - std::floor(static_cast<f64>(box.min.z) / cs) + 1.0;
    return sx > 0.0 && sy > 0.0 && sz > 0.0 && (sx * sy * sz) <= static_cast<f64>(kMaxGridCellsPerBox);
}

[[nodiscard]] core::Bounds CapsuleQueryBounds(const CharacterBody& ch, const Vec3& pos, f32 pad) noexcept {
    return core::Bounds{
        Vec3{pos.x - ch.radius - pad, pos.y - ch.half_height - pad, pos.z - ch.radius - pad},
        Vec3{pos.x + ch.radius + pad, pos.y + ch.half_height + pad, pos.z + ch.radius + pad},
    };
}

[[nodiscard]] core::Bounds GroundQueryBounds(const CharacterBody& ch, f32 pad) noexcept {
    const f32 feet_y = ch.position.y - ch.half_height;
    const f32 max_y = feet_y + ch.step_height + kGroundSnapMargin;
    return core::Bounds{
        Vec3{ch.position.x - ch.radius - pad, feet_y - pad, ch.position.z - ch.radius - pad},
        Vec3{ch.position.x + ch.radius + pad, max_y + pad, ch.position.z + ch.radius + pad},
    };
}

[[nodiscard]] bool BoundsContains(const core::Bounds& outer, const core::Bounds& inner) noexcept {
    return inner.min.x >= outer.min.x && inner.max.x <= outer.max.x && inner.min.y >= outer.min.y &&
           inner.max.y <= outer.max.y && inner.min.z >= outer.min.z && inner.max.z <= outer.max.z;
}

void GatherStaticCandidates(SpatialHashGrid& grid, Span<const usize> large_indices,
                            std::vector<entt::entity>& query_entities, std::vector<usize>& out_candidates,
                            const core::Bounds& qbox, usize min_index, bool has_min_index) {
    grid.QueryAabb(qbox, query_entities);
    out_candidates.clear();
    for (const entt::entity e : query_entities) {
        const usize idx = static_cast<usize>(entt::to_integral(e));
        if (!has_min_index || idx > min_index) out_candidates.push_back(idx);
    }
    for (const usize idx : large_indices) {
        if (!has_min_index || idx > min_index) out_candidates.push_back(idx);
    }
    std::ranges::sort(out_candidates);
}

[[nodiscard]] bool CapsuleHorizontalOverlapsAabb(const CharacterBody& ch, const Vec3& pos, const Aabb& box) noexcept {
    const f32 cx = std::clamp(pos.x, box.min.x, box.max.x);
    const f32 cz = std::clamp(pos.z, box.min.z, box.max.z);
    const f32 dx = pos.x - cx;
    const f32 dz = pos.z - cz;
    return (dx * dx + dz * dz) < (ch.radius * ch.radius);
}

[[nodiscard]] bool CapsuleOverlapsAabb(const CharacterBody& ch, const Vec3& pos, const Aabb& box) noexcept {
    const f32 feet_y = pos.y - ch.half_height;
    const f32 head_y = pos.y + ch.half_height;
    if (head_y <= box.min.y || feet_y >= box.max.y) return false;
    return CapsuleHorizontalOverlapsAabb(ch, pos, box);
}

void PushOutAxisAligned(CharacterBody& ch, Vec3& target, const Aabb& bounds) noexcept {
    const f32 pen_left = std::abs(target.x - bounds.min.x);
    const f32 pen_right = std::abs(bounds.max.x - target.x);
    const f32 pen_back = std::abs(target.z - bounds.min.z);
    const f32 pen_front = std::abs(bounds.max.z - target.z);
    const f32 m = std::min({pen_left, pen_right, pen_back, pen_front});
    if (m == pen_left) {
        target.x = bounds.min.x - ch.radius;
        ch.velocity.x = 0.0f;
    } else if (m == pen_right) {
        target.x = bounds.max.x + ch.radius;
        ch.velocity.x = 0.0f;
    } else if (m == pen_back) {
        target.z = bounds.min.z - ch.radius;
        ch.velocity.z = 0.0f;
    } else {
        target.z = bounds.max.z + ch.radius;
        ch.velocity.z = 0.0f;
    }
}

[[nodiscard]] bool ResolveSingleCharacterBox(CharacterBody& ch, Vec3& target, const Aabb& bounds) noexcept {
    if (!CapsuleOverlapsAabb(ch, target, bounds)) return false;

    const f32 feet_y = target.y - ch.half_height;
    const f32 step_rise = bounds.max.y - feet_y;
    if (step_rise > 0.0f && step_rise <= ch.step_height) {
        Vec3 stepped = target;
        stepped.y = bounds.max.y + ch.half_height;
        if (!CapsuleOverlapsAabb(ch, stepped, bounds)) {
            target = stepped;
            ch.grounded = true;
            return true;
        }
    }

    const f32 cx = std::clamp(target.x, bounds.min.x, bounds.max.x);
    const f32 cz = std::clamp(target.z, bounds.min.z, bounds.max.z);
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
        return true;
    }

    PushOutAxisAligned(ch, target, bounds);
    return true;
}

[[nodiscard]] bool ResolveSingleGroundBox(CharacterBody& ch, const Aabb& bounds) noexcept {
    if (!CapsuleHorizontalOverlapsAabb(ch, ch.position, bounds)) return false;
    const f32 feet_y = ch.position.y - ch.half_height;
    if (feet_y <= bounds.max.y && feet_y >= bounds.max.y - ch.step_height - kGroundSnapMargin &&
        ch.velocity.y <= 0.0f) {
        ch.position.y = bounds.max.y + ch.half_height;
        ch.velocity.y = 0.0f;
        ch.grounded = true;
        return true;
    }
    return false;
}

} // namespace

u32 PhysicsWorld::CreateCharacter(const CharacterBody& initial) {
    CharacterBody ch = initial;
    ch.id = m_next_char_id++;
    m_characters.push_back(ch);
    return ch.id;
}

CharacterBody* PhysicsWorld::Character(u32 id) noexcept {
    for (CharacterBody& ch : m_characters) {
        if (ch.id == id) return &ch;
    }
    return nullptr;
}

const CharacterBody* PhysicsWorld::Character(u32 id) const noexcept {
    for (const CharacterBody& ch : m_characters) {
        if (ch.id == id) return &ch;
    }
    return nullptr;
}

void PhysicsWorld::ResolveCharacterBoxes(CharacterBody& ch, Vec3 move_delta) const noexcept {
    Vec3 target = ch.position + Vec3{move_delta.x, 0.0f, move_delta.z};
    for (const StaticCollider& col : m_static_boxes) {
        (void)ResolveSingleCharacterBox(ch, target, col.bounds);
    }
    ch.position = target;
}

void PhysicsWorld::Impl::EnsureStaticGridBuilt(Span<const StaticCollider> static_boxes) {
    if (!static_grid_dirty) return;
    static_grid.clear();
    large_static_indices.clear();
    for (usize i = 0u; i < static_boxes.size(); ++i) {
        const Aabb& b = static_boxes[i].bounds;
        if (FitsInSpatialGrid(b)) {
            static_grid.insert(static_cast<entt::entity>(i), core::Bounds{b.min, b.max});
        } else {
            large_static_indices.push_back(i);
        }
    }
    static_grid_dirty = false;
}

void PhysicsWorld::Impl::ResolveCharacterBoxes(Span<const StaticCollider> static_boxes, CharacterBody& ch,
                                               Vec3 move_delta) {
    Vec3 target = ch.position + Vec3{move_delta.x, 0.0f, move_delta.z};
    core::Bounds qbox = CapsuleQueryBounds(ch, target, kBroadphasePad);
    GatherStaticCandidates(static_grid, large_static_indices, query_entities, candidate_indices, qbox, 0u, false);

    for (usize cursor = 0u; cursor < candidate_indices.size();) {
        const usize idx = candidate_indices[cursor++];
        if (!ResolveSingleCharacterBox(ch, target, static_boxes[idx].bounds)) continue;
        const core::Bounds needed = CapsuleQueryBounds(ch, target, 0.0f);
        if (!BoundsContains(qbox, needed)) {
            qbox = CapsuleQueryBounds(ch, target, kBroadphasePad);
            GatherStaticCandidates(static_grid, large_static_indices, query_entities, candidate_indices, qbox, idx,
                                   true);
            cursor = 0u;
        }
    }

    ch.position = target;
}

void PhysicsWorld::Impl::ResolveCharacterGroundBoxes(Span<const StaticCollider> static_boxes, CharacterBody& ch) {
    if (ch.velocity.y > 0.0f) return;
    core::Bounds qbox = GroundQueryBounds(ch, kBroadphasePad);
    GatherStaticCandidates(static_grid, large_static_indices, query_entities, candidate_indices, qbox, 0u, false);

    for (usize cursor = 0u; cursor < candidate_indices.size();) {
        const usize idx = candidate_indices[cursor++];
        if (!ResolveSingleGroundBox(ch, static_boxes[idx].bounds)) continue;
        const core::Bounds needed = GroundQueryBounds(ch, 0.0f);
        if (!BoundsContains(qbox, needed)) {
            qbox = GroundQueryBounds(ch, kBroadphasePad);
            GatherStaticCandidates(static_grid, large_static_indices, query_entities, candidate_indices, qbox, idx,
                                   true);
            cursor = 0u;
        }
    }
}

CharacterInput FindCharacterInput(u32 char_id, Span<const std::pair<u32, CharacterInput>> inputs) noexcept {
    for (const auto& [cid, ci] : inputs) {
        if (cid == char_id) return ci;
    }
    return CharacterInput{};
}

void ResolveCharacterGroundBoxes(CharacterBody& ch, Span<const StaticCollider> static_boxes) noexcept {
    for (const StaticCollider& col : static_boxes) {
        (void)ResolveSingleGroundBox(ch, col.bounds);
    }
}

void ResolveCharacterHeightfield(CharacterBody& ch, const Heightfield& heightfield, f32 dt) noexcept {
    if (!heightfield.Valid()) return;
    const f32 ground_y = heightfield.SampleHeight(ch.position.x, ch.position.z);
    const f32 min_center_y = ground_y + ch.half_height;
    if (ch.position.y > min_center_y) return;

    const Vec3 normal = heightfield.SampleNormal(ch.position.x, ch.position.z);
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

} // namespace sim
