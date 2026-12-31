#include <engine/core/hash.hpp>

#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace sim {

namespace {

void FnvMixBodyBytes(u64& h, const void* ptr, usize len) noexcept {
    h = core::Fnv1a64Update(h, std::span<const u8>{static_cast<const u8*>(ptr), len});
}

#if defined(ENGINE_HAS_BOX3D)
[[nodiscard]] bool RigidBodyDescMatches(const RigidBodyDesc& a, const RigidBodyDesc& b) noexcept {
    return a.kind == b.kind && a.shape == b.shape && a.half_extents.x == b.half_extents.x &&
           a.half_extents.y == b.half_extents.y && a.half_extents.z == b.half_extents.z && a.radius == b.radius &&
           a.half_height == b.half_height && a.density == b.density && a.layer == b.layer;
}
#endif

} // namespace

#if defined(ENGINE_HAS_BOX3D)
void PhysicsWorld::Impl::CreateBox3dRigidBody(u32 id, const RigidBodyDesc& desc) {
    if (!b3World_IsValid(world)) return;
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
    const b3BodyId bid = b3CreateBody(world, &bdef);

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
    bodies[id] = bid;
    rigid_descs[id] = desc;
}
#endif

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
        m_impl->CreateBox3dRigidBody(id, desc);
        m_impl->rigid_body_ids.push_back(id);
    }
#else
    if (m_impl) {
        m_impl->bodies[id] = FallbackBody{desc, desc.position, Vec3{0.0f, 0.0f, 0.0f}};
        m_impl->rigid_body_ids.push_back(id);
    }
#endif
    return id;
}

void PhysicsWorld::Impl::SnapshotRigidBodies(std::vector<RigidBodySnapshot>& out) const {
    out.clear();
    out.reserve(rigid_body_ids.size());
#if defined(ENGINE_HAS_BOX3D)
    for (const u32 id : rigid_body_ids) {
        const auto bit = bodies.find(id);
        const auto dit = rigid_descs.find(id);
        if (bit == bodies.end() || dit == rigid_descs.end() || !b3Body_IsValid(bit->second)) continue;
        const b3Pos p = b3Body_GetPosition(bit->second);
        const b3Quat q = b3Body_GetRotation(bit->second);
        const b3Vec3 lv = b3Body_GetLinearVelocity(bit->second);
        const b3Vec3 av = b3Body_GetAngularVelocity(bit->second);
        out.push_back(RigidBodySnapshot{
            .id = id,
            .desc = dit->second,
            .position = Vec3{static_cast<f32>(p.x), static_cast<f32>(p.y), static_cast<f32>(p.z)},
            .rotation = core::Vec4{q.v.x, q.v.y, q.v.z, q.s},
            .linear_velocity = Vec3{lv.x, lv.y, lv.z},
            .angular_velocity = Vec3{av.x, av.y, av.z},
            .awake = b3Body_IsAwake(bit->second),
        });
    }
#else
    for (const u32 id : rigid_body_ids) {
        const auto it = bodies.find(id);
        if (it == bodies.end()) continue;
        const FallbackBody& b = it->second;
        out.push_back(RigidBodySnapshot{
            .id = id,
            .desc = b.desc,
            .position = b.position,
            .rotation = core::Vec4{0.0f, 0.0f, 0.0f, 1.0f},
            .linear_velocity = b.velocity,
            .angular_velocity = Vec3{0.0f, 0.0f, 0.0f},
            .awake = true,
        });
    }
#endif
}

void PhysicsWorld::Impl::RestoreRigidBodies(Span<const RigidBodySnapshot> snaps, u32& next_box_id) {
#if defined(ENGINE_HAS_BOX3D)
    if (!b3World_IsValid(world)) return;
    for (const u32 old_id : rigid_body_ids) {
        const bool keep = std::ranges::any_of(snaps, [old_id](const RigidBodySnapshot& s) { return s.id == old_id; });
        if (keep) continue;
        if (const auto it = bodies.find(old_id); it != bodies.end()) {
            if (b3Body_IsValid(it->second)) b3DestroyBody(it->second);
            bodies.erase(it);
        }
        rigid_descs.erase(old_id);
    }
    rigid_body_ids.clear();
    rigid_body_ids.reserve(snaps.size());
    for (const RigidBodySnapshot& rs : snaps) {
        const auto bit = bodies.find(rs.id);
        const auto dit = rigid_descs.find(rs.id);
        const bool reusable = bit != bodies.end() && dit != rigid_descs.end() && b3Body_IsValid(bit->second) &&
                              RigidBodyDescMatches(dit->second, rs.desc);
        if (!reusable) {
            if (bit != bodies.end() && b3Body_IsValid(bit->second)) {
                b3DestroyBody(bit->second);
            }
            CreateBox3dRigidBody(rs.id, rs.desc);
        }
        const b3BodyId bid = bodies.at(rs.id);
        b3Body_SetTransform(bid, b3Pos{rs.position.x, rs.position.y, rs.position.z},
                            b3Quat{b3Vec3{rs.rotation.x, rs.rotation.y, rs.rotation.z}, rs.rotation.w});
        b3Body_SetLinearVelocity(bid, b3Vec3{rs.linear_velocity.x, rs.linear_velocity.y, rs.linear_velocity.z});
        b3Body_SetAngularVelocity(bid, b3Vec3{rs.angular_velocity.x, rs.angular_velocity.y, rs.angular_velocity.z});
        b3Body_SetAwake(bid, rs.awake);
        rigid_body_ids.push_back(rs.id);
        next_box_id = std::max(next_box_id, rs.id + 1u);
    }
#else
    bodies.clear();
    rigid_body_ids.clear();
    rigid_body_ids.reserve(snaps.size());
    for (const RigidBodySnapshot& rs : snaps) {
        bodies[rs.id] = FallbackBody{rs.desc, rs.position, rs.linear_velocity};
        rigid_body_ids.push_back(rs.id);
        next_box_id = std::max(next_box_id, rs.id + 1u);
    }
#endif
    std::ranges::sort(rigid_body_ids);
}

void PhysicsWorld::Impl::HashRigidBodies(u64& h) const noexcept {
    const usize count = rigid_body_ids.size();
    FnvMixBodyBytes(h, &count, sizeof(count));
#if defined(ENGINE_HAS_BOX3D)
    for (const u32 id : rigid_body_ids) {
        const auto bit = bodies.find(id);
        if (bit == bodies.end() || !b3Body_IsValid(bit->second)) continue;
        const b3Pos p = b3Body_GetPosition(bit->second);
        const b3Quat q = b3Body_GetRotation(bit->second);
        const b3Vec3 lv = b3Body_GetLinearVelocity(bit->second);
        const b3Vec3 av = b3Body_GetAngularVelocity(bit->second);
        const Vec3 pos{static_cast<f32>(p.x), static_cast<f32>(p.y), static_cast<f32>(p.z)};
        const core::Vec4 rot{q.v.x, q.v.y, q.v.z, q.s};
        const Vec3 lin{lv.x, lv.y, lv.z};
        const Vec3 ang{av.x, av.y, av.z};
        const u8 awake = b3Body_IsAwake(bit->second) ? 1u : 0u;
        FnvMixBodyBytes(h, &id, sizeof(id));
        FnvMixBodyBytes(h, &pos, sizeof(pos));
        FnvMixBodyBytes(h, &rot, sizeof(rot));
        FnvMixBodyBytes(h, &lin, sizeof(lin));
        FnvMixBodyBytes(h, &ang, sizeof(ang));
        FnvMixBodyBytes(h, &awake, sizeof(awake));
    }
#else
    for (const u32 id : rigid_body_ids) {
        const auto it = bodies.find(id);
        if (it == bodies.end()) continue;
        FnvMixBodyBytes(h, &id, sizeof(id));
        FnvMixBodyBytes(h, &it->second.position, sizeof(it->second.position));
        FnvMixBodyBytes(h, &it->second.velocity, sizeof(it->second.velocity));
    }
#endif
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
