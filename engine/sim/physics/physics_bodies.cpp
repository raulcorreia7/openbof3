#include "physics_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace sim {

#if !defined(ENGINE_HAS_BOX3D)
namespace {

[[nodiscard]] bool aabb_overlaps(const Aabb& a, const Aabb& b) noexcept {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y && a.min.z <= b.max.z &&
           a.max.z >= b.min.z;
}

[[nodiscard]] bool ray_hits_aabb(Vec3 origin, Vec3 dir, f32 max_dist, const Aabb& box, f32& out_t,
                                 Vec3& out_normal) noexcept {
    f32 tmin = 0.0f;
    f32 tmax = max_dist;
    Vec3 hit_n{0.0f, 1.0f, 0.0f};

    const std::array<f32, kAxisCount> o{origin.x, origin.y, origin.z};
    const std::array<f32, kAxisCount> d{dir.x, dir.y, dir.z};
    const std::array<f32, kAxisCount> bmin{box.min.x, box.min.y, box.min.z};
    const std::array<f32, kAxisCount> bmax{box.max.x, box.max.y, box.max.z};

    for (usize axis = 0u; axis < kAxisCount; ++axis) {
        if (core::NearZero(d[axis], kRayDirEps)) {
            if (o[axis] < bmin[axis] || o[axis] > bmax[axis]) return false;
            continue;
        }
        const f32 inv = 1.0f / d[axis];
        f32 t1 = (bmin[axis] - o[axis]) * inv;
        f32 t2 = (bmax[axis] - o[axis]) * inv;
        f32 sign = -1.0f;
        if (t1 > t2) {
            std::swap(t1, t2);
            sign = 1.0f;
        }
        if (t1 > tmin) {
            tmin = t1;
            hit_n = Vec3{axis == 0u ? sign : 0.0f, axis == 1u ? sign : 0.0f, axis == 2u ? sign : 0.0f};
        }
        tmax = std::min(tmax, t2);
        if (tmin > tmax) return false;
    }
    out_t = tmin;
    out_normal = hit_n;
    return true;
}

} // namespace

void StepFallbackBodies(ankerl::unordered_dense::map<u32, FallbackBody>& bodies, f32 dt) noexcept {
    for (auto& [id, body] : bodies) {
        if (body.desc.kind == BodyKind::Dynamic) {
            body.velocity.y += kDefaultGravityY * dt;
            body.position += body.velocity * dt;
        }
    }
}
#endif

u32 PhysicsWorld::AddStaticBox(const Aabb& bounds, u32 layer) {
    const u32 id = m_next_box_id++;
    m_static_boxes.push_back(StaticCollider{id, bounds, layer});
    if (m_impl) m_impl->static_grid_dirty = true;

#if defined(ENGINE_HAS_BOX3D)
    if (m_impl && b3World_IsValid(m_impl->world)) {
        const Vec3 center = (bounds.min + bounds.max) * kHalfFactor;
        const Vec3 half = (bounds.max - bounds.min) * kHalfFactor;
        if (half.x > kMinBoxHalfExtent && half.y > kMinBoxHalfExtent && half.z > kMinBoxHalfExtent) {
            b3BodyDef bdef = b3DefaultBodyDef();
            bdef.type = b3_staticBody;
            bdef.position = {center.x, center.y, center.z};
            bdef.userData = reinterpret_cast<void*>(static_cast<uptr>(id));
            const b3BodyId bid = b3CreateBody(m_impl->world, &bdef);
            const b3BoxHull box = b3MakeBoxHull(half.x, half.y, half.z);
            b3ShapeDef sdef = b3DefaultShapeDef();
            (void)b3CreateHullShape(bid, &sdef, &box.base);
            m_impl->bodies[id] = bid;
        }
    }
#endif
    return id;
}

u32 PhysicsWorld::CreateRigidBody(const RigidBodyDesc& desc) {
    const u32 id = m_next_box_id++;
#if defined(ENGINE_HAS_BOX3D)
    if (m_impl && b3World_IsValid(m_impl->world)) {
        b3BodyDef bdef = b3DefaultBodyDef();
        if (desc.kind == BodyKind::Static) {
            bdef.type = b3_staticBody;
        } else if (desc.kind == BodyKind::Kinematic) {
            bdef.type = b3_kinematicBody;
        } else {
            bdef.type = b3_dynamicBody;
        }
        bdef.position = {desc.position.x, desc.position.y, desc.position.z};
        bdef.userData = reinterpret_cast<void*>(static_cast<uptr>(id));
        const b3BodyId bid = b3CreateBody(m_impl->world, &bdef);

        b3ShapeDef sdef = b3DefaultShapeDef();
        sdef.density = desc.density;
        if (desc.shape == ShapeKind::Sphere) {
            const b3Sphere sphere{{0.0f, 0.0f, 0.0f}, std::max(desc.radius, kMinShapeExtent)};
            (void)b3CreateSphereShape(bid, &sdef, &sphere);
        } else if (desc.shape == ShapeKind::Capsule) {
            const f32 hh = std::max(desc.half_height, kMinShapeExtent);
            const b3Capsule cap{{0.0f, -hh, 0.0f}, {0.0f, hh, 0.0f}, std::max(desc.radius, kMinShapeExtent)};
            (void)b3CreateCapsuleShape(bid, &sdef, &cap);
        } else {
            const b3BoxHull box = b3MakeBoxHull(std::max(desc.half_extents.x, kMinShapeExtent),
                                                std::max(desc.half_extents.y, kMinShapeExtent),
                                                std::max(desc.half_extents.z, kMinShapeExtent));
            (void)b3CreateHullShape(bid, &sdef, &box.base);
        }
        m_impl->bodies[id] = bid;
    }
#else
    if (m_impl) {
        m_impl->bodies[id] = FallbackBody{desc, desc.position, Vec3{0.0f, 0.0f, 0.0f}};
    }
#endif
    return id;
}

Opt<Vec3> PhysicsWorld::BodyPosition(u32 body_id) const noexcept {
    if (!m_impl) return std::nullopt;
#if defined(ENGINE_HAS_BOX3D)
    const auto it = m_impl->bodies.find(body_id);
    if (it == m_impl->bodies.end() || !b3Body_IsValid(it->second)) return std::nullopt;
    const b3Pos p = b3Body_GetPosition(it->second);
    return Vec3{static_cast<f32>(p.x), static_cast<f32>(p.y), static_cast<f32>(p.z)};
#else
    const auto it = m_impl->bodies.find(body_id);
    if (it == m_impl->bodies.end()) return std::nullopt;
    return it->second.position;
#endif
}

RayHit PhysicsWorld::Raycast(Vec3 origin, Vec3 direction, f32 max_distance) const {
    RayHit out{};
    if (max_distance <= 0.0f) return out;
    const f32 len = std::sqrt(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (len < kMinNormalLen) return out;
    const Vec3 unit = direction / len;

#if defined(ENGINE_HAS_BOX3D)
    if (m_impl && b3World_IsValid(m_impl->world)) {
        const b3Pos o{origin.x, origin.y, origin.z};
        const b3Vec3 tr{unit.x * max_distance, unit.y * max_distance, unit.z * max_distance};
        const b3QueryFilter filter = b3DefaultQueryFilter();
        const b3RayResult res = b3World_CastRayClosest(m_impl->world, o, tr, filter);
        if (res.hit) {
            out.hit = true;
            out.fraction = res.fraction;
            out.point =
                Vec3{static_cast<f32>(res.point.x), static_cast<f32>(res.point.y), static_cast<f32>(res.point.z)};
            out.normal = Vec3{res.normal.x, res.normal.y, res.normal.z};
            const b3BodyId bid = b3Shape_GetBody(res.shapeId);
            out.body_id = static_cast<u32>(reinterpret_cast<uptr>(b3Body_GetUserData(bid)));
        }
    }
#else
    f32 best_t = max_distance;
    for (const StaticCollider& col : m_static_boxes) {
        f32 t = 0.0f;
        Vec3 n{};
        if (ray_hits_aabb(origin, unit, max_distance, col.bounds, t, n) && (!out.hit || t < best_t)) {
            best_t = t;
            out.hit = true;
            out.body_id = col.id;
            out.fraction = t / max_distance;
            out.point = origin + unit * t;
            out.normal = n;
        }
    }
#endif
    return out;
}

std::vector<u32> PhysicsWorld::OverlapAabb(const Aabb& query) const {
    std::vector<u32> hits;
#if defined(ENGINE_HAS_BOX3D)
    if (m_impl && b3World_IsValid(m_impl->world)) {
        const b3AABB aabb{{query.min.x, query.min.y, query.min.z}, {query.max.x, query.max.y, query.max.z}};
        const b3QueryFilter filter = b3DefaultQueryFilter();
        auto cb = [](b3ShapeId shape_id, void* ctx) -> bool {
            auto* out_vec = static_cast<std::vector<u32>*>(ctx);
            const b3BodyId bid = b3Shape_GetBody(shape_id);
            const u32 id = static_cast<u32>(reinterpret_cast<uptr>(b3Body_GetUserData(bid)));
            if (id != 0u) out_vec->push_back(id);
            return true;
        };
        (void)b3World_OverlapAABB(m_impl->world, aabb, filter, cb, &hits);
    }
#else
    for (const StaticCollider& col : m_static_boxes) {
        if (aabb_overlaps(query, col.bounds)) hits.push_back(col.id);
    }
#endif
    std::ranges::sort(hits);
    const auto [dup_first, dup_last] = std::ranges::unique(hits);
    hits.erase(dup_first, dup_last);
    return hits;
}

} // namespace sim
