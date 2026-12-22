#include <engine/core/profile.hpp>
#include <engine/sim/physics.hpp>
#include <foundation/base/hash.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <cstring>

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

namespace engine::physics {

namespace {

[[maybe_unused]] constexpr f32 kRayDirEps = 1e-8f;
constexpr f32 kMinNormalLen = 1e-6f;
[[maybe_unused]] constexpr f32 kMinBoxHalfExtent = 1e-4f;
constexpr f32 kMinPenetrationDistSq = 1e-8f;

void fnv_mix_bytes(u64& h, const void* ptr, usize len) noexcept {
    h = foundation::base::fnv1a64_update(h, std::span<const u8>{static_cast<const u8*>(ptr), len});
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

#if !defined(ENGINE_HAS_BOX3D)
struct FallbackBody {
    RigidBodyDesc desc;
    Vec3 position;
    Vec3 velocity{0.0f, 0.0f, 0.0f};
};

[[nodiscard]] bool aabb_overlaps(const Aabb& a, const Aabb& b) noexcept {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y && a.min.z <= b.max.z &&
           a.max.z >= b.min.z;
}

[[nodiscard]] bool ray_hits_aabb(Vec3 origin, Vec3 dir, f32 max_dist, const Aabb& box, f32& out_t,
                                 Vec3& out_normal) noexcept {
    f32 tmin = 0.0f;
    f32 tmax = max_dist;
    Vec3 hit_n{0.0f, 1.0f, 0.0f};

    const f32 o[3] = {origin.x, origin.y, origin.z};
    const f32 d[3] = {dir.x, dir.y, dir.z};
    const f32 bmin[3] = {box.min.x, box.min.y, box.min.z};
    const f32 bmax[3] = {box.max.x, box.max.y, box.max.z};

    for (int axis = 0; axis < 3; ++axis) {
        if (near_zero(d[axis], kRayDirEps)) {
            if (o[axis] < bmin[axis] || o[axis] > bmax[axis]) return false;
            continue;
        }
        f32 inv = 1.0f / d[axis];
        f32 t1 = (bmin[axis] - o[axis]) * inv;
        f32 t2 = (bmax[axis] - o[axis]) * inv;
        f32 sign = -1.0f;
        if (t1 > t2) {
            std::swap(t1, t2);
            sign = 1.0f;
        }
        if (t1 > tmin) {
            tmin = t1;
            hit_n = Vec3{axis == 0 ? sign : 0.0f, axis == 1 ? sign : 0.0f, axis == 2 ? sign : 0.0f};
        }
        tmax = std::min(tmax, t2);
        if (tmin > tmax) return false;
    }
    out_t = tmin;
    out_normal = hit_n;
    return true;
}
#endif

} // namespace

struct PhysicsWorld::Impl {
#if defined(ENGINE_HAS_BOX3D)
    b3WorldId world = b3_nullWorldId;
    ankerl::unordered_dense::map<u32, b3BodyId> bodies;
    b3BodyId heightfield_body = b3_nullBodyId;
    b3HeightFieldData* heightfield_data = nullptr;

    Impl() {
        b3WorldDef def = b3DefaultWorldDef();
        def.gravity = {0.0f, -20.0f, 0.0f};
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

PhysicsWorld::PhysicsWorld() : impl_(std::make_unique<Impl>()) {}
PhysicsWorld::~PhysicsWorld() = default;
PhysicsWorld::PhysicsWorld(PhysicsWorld&&) noexcept = default;
PhysicsWorld& PhysicsWorld::operator=(PhysicsWorld&&) noexcept = default;

cstr PhysicsWorld::backend_name() noexcept {
#if defined(ENGINE_HAS_BOX3D)
    return "box3d";
#else
    return "fallback";
#endif
}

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
    return len > kMinNormalLen ? (n / len) : Vec3{0.0f, 1.0f, 0.0f};
}

void PhysicsWorld::set_heightfield(Heightfield hf) {
    heightfield_ = std::move(hf);
#if defined(ENGINE_HAS_BOX3D)
    if (!impl_ || !b3World_IsValid(impl_->world)) return;
    if (b3Body_IsValid(impl_->heightfield_body)) {
        b3DestroyBody(impl_->heightfield_body);
        impl_->heightfield_body = b3_nullBodyId;
    }
    if (impl_->heightfield_data != nullptr) {
        b3DestroyHeightField(impl_->heightfield_data);
        impl_->heightfield_data = nullptr;
    }
    if (!heightfield_.valid()) return;

    auto [min_it, max_it] = std::ranges::minmax_element(heightfield_.heights);
    f32 min_h = *min_it;
    f32 max_h = *max_it;
    if (max_h <= min_h) max_h = min_h + 1.0f;

    std::vector<f32> hcopy = heightfield_.heights;
    b3HeightFieldDef hf_def{};
    hf_def.heights = hcopy.data();
    hf_def.materialIndices = nullptr;
    hf_def.scale = {heightfield_.cell_size, 1.0f, heightfield_.cell_size};
    hf_def.countX = static_cast<int>(heightfield_.width);
    hf_def.countZ = static_cast<int>(heightfield_.depth);
    hf_def.globalMinimumHeight = min_h;
    hf_def.globalMaximumHeight = max_h;
    hf_def.clockwiseWinding = false;

    impl_->heightfield_data = b3CreateHeightField(&hf_def);
    if (impl_->heightfield_data != nullptr) {
        b3BodyDef bdef = b3DefaultBodyDef();
        bdef.type = b3_staticBody;
        bdef.position = {heightfield_.origin.x, heightfield_.origin.y, heightfield_.origin.z};
        impl_->heightfield_body = b3CreateBody(impl_->world, &bdef);
        b3ShapeDef sdef = b3DefaultShapeDef();
        (void)b3CreateHeightFieldShape(impl_->heightfield_body, &sdef, impl_->heightfield_data);
    }
#endif
}

u32 PhysicsWorld::add_static_box(const Aabb& bounds, u32 layer) {
    const u32 id = next_box_id_++;
    static_boxes_.push_back(StaticCollider{id, bounds, layer});

#if defined(ENGINE_HAS_BOX3D)
    if (impl_ && b3World_IsValid(impl_->world)) {
        const Vec3 center = (bounds.min + bounds.max) * 0.5f;
        const Vec3 half = (bounds.max - bounds.min) * 0.5f;
        if (half.x > kMinBoxHalfExtent && half.y > kMinBoxHalfExtent && half.z > kMinBoxHalfExtent) {
            b3BodyDef bdef = b3DefaultBodyDef();
            bdef.type = b3_staticBody;
            bdef.position = {center.x, center.y, center.z};
            bdef.userData = reinterpret_cast<void*>(static_cast<uptr>(id));
            const b3BodyId bid = b3CreateBody(impl_->world, &bdef);
            const b3BoxHull box = b3MakeBoxHull(half.x, half.y, half.z);
            b3ShapeDef sdef = b3DefaultShapeDef();
            (void)b3CreateHullShape(bid, &sdef, &box.base);
            impl_->bodies[id] = bid;
        }
    }
#endif
    return id;
}

u32 PhysicsWorld::create_rigid_body(const RigidBodyDesc& desc) {
    const u32 id = next_box_id_++;
#if defined(ENGINE_HAS_BOX3D)
    if (impl_ && b3World_IsValid(impl_->world)) {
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
        const b3BodyId bid = b3CreateBody(impl_->world, &bdef);

        b3ShapeDef sdef = b3DefaultShapeDef();
        sdef.density = desc.density;
        if (desc.shape == ShapeKind::Sphere) {
            const b3Sphere sphere{{0.0f, 0.0f, 0.0f}, std::max(desc.radius, 0.01f)};
            (void)b3CreateSphereShape(bid, &sdef, &sphere);
        } else if (desc.shape == ShapeKind::Capsule) {
            const f32 hh = std::max(desc.half_height, 0.01f);
            const b3Capsule cap{{0.0f, -hh, 0.0f}, {0.0f, hh, 0.0f}, std::max(desc.radius, 0.01f)};
            (void)b3CreateCapsuleShape(bid, &sdef, &cap);
        } else {
            const b3BoxHull box =
                b3MakeBoxHull(std::max(desc.half_extents.x, 0.01f), std::max(desc.half_extents.y, 0.01f),
                              std::max(desc.half_extents.z, 0.01f));
            (void)b3CreateHullShape(bid, &sdef, &box.base);
        }
        impl_->bodies[id] = bid;
    }
#else
    if (impl_) {
        impl_->bodies[id] = FallbackBody{desc, desc.position, Vec3{0.0f, 0.0f, 0.0f}};
    }
#endif
    return id;
}

Opt<Vec3> PhysicsWorld::body_position(u32 body_id) const noexcept {
    if (!impl_) return std::nullopt;
#if defined(ENGINE_HAS_BOX3D)
    const auto it = impl_->bodies.find(body_id);
    if (it == impl_->bodies.end() || !b3Body_IsValid(it->second)) return std::nullopt;
    const b3Pos p = b3Body_GetPosition(it->second);
    return Vec3{static_cast<f32>(p.x), static_cast<f32>(p.y), static_cast<f32>(p.z)};
#else
    const auto it = impl_->bodies.find(body_id);
    if (it == impl_->bodies.end()) return std::nullopt;
    return it->second.position;
#endif
}

RayHit PhysicsWorld::raycast(Vec3 origin, Vec3 direction, f32 max_distance) const {
    RayHit out{};
    if (max_distance <= 0.0f) return out;
    const f32 len = std::sqrt(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (len < kMinNormalLen) return out;
    const Vec3 unit = direction / len;

#if defined(ENGINE_HAS_BOX3D)
    if (impl_ && b3World_IsValid(impl_->world)) {
        const b3Pos o{origin.x, origin.y, origin.z};
        const b3Vec3 tr{unit.x * max_distance, unit.y * max_distance, unit.z * max_distance};
        const b3QueryFilter filter = b3DefaultQueryFilter();
        const b3RayResult res = b3World_CastRayClosest(impl_->world, o, tr, filter);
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
    f32 best_t = max_distance + 1.0f;
    for (const StaticCollider& col : static_boxes_) {
        f32 t = 0.0f;
        Vec3 n{};
        if (ray_hits_aabb(origin, unit, max_distance, col.bounds, t, n) && t < best_t) {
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

std::vector<u32> PhysicsWorld::overlap_aabb(const Aabb& query) const {
    std::vector<u32> hits;
#if defined(ENGINE_HAS_BOX3D)
    if (impl_ && b3World_IsValid(impl_->world)) {
        const b3AABB aabb{{query.min.x, query.min.y, query.min.z}, {query.max.x, query.max.y, query.max.z}};
        const b3QueryFilter filter = b3DefaultQueryFilter();
        auto cb = [](b3ShapeId shape_id, void* ctx) -> bool {
            auto* out_vec = static_cast<std::vector<u32>*>(ctx);
            const b3BodyId bid = b3Shape_GetBody(shape_id);
            const u32 id = static_cast<u32>(reinterpret_cast<uptr>(b3Body_GetUserData(bid)));
            if (id != 0u && std::ranges::find(*out_vec, id) == out_vec->end()) {
                out_vec->push_back(id);
            }
            return true;
        };
        (void)b3World_OverlapAABB(impl_->world, aabb, filter, cb, &hits);
    }
#else
    for (const StaticCollider& col : static_boxes_) {
        if (aabb_overlaps(query, col.bounds)) hits.push_back(col.id);
    }
#endif
    std::ranges::sort(hits);
    return hits;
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
        f32 dx = target.x - cx;
        f32 dz = target.z - cz;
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

namespace {

[[nodiscard]] CharacterInput find_character_input(u32 char_id,
                                                  Span<const std::pair<u32, CharacterInput>> inputs) noexcept {
    for (const auto& [cid, ci] : inputs) {
        if (cid == char_id) return ci;
    }
    return CharacterInput{};
}

void resolve_character_ground_boxes(CharacterBody& ch, Span<const StaticCollider> static_boxes) noexcept {
    for (const StaticCollider& col : static_boxes) {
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
        ch.position.x += normal.x * (std::abs(ch.gravity) * dt * dt * 2.0f);
        ch.position.z += normal.z * (std::abs(ch.gravity) * dt * dt * 2.0f);
        ch.velocity.y = 0.0f;
        ch.grounded = false;
    }
}

#if !defined(ENGINE_HAS_BOX3D)
void step_fallback_bodies(ankerl::unordered_dense::map<u32, FallbackBody>& bodies, f32 dt) noexcept {
    for (auto& [id, body] : bodies) {
        if (body.desc.kind == BodyKind::Dynamic) {
            body.velocity.y += -20.0f * dt;
            body.position += body.velocity * dt;
        }
    }
}
#endif

} // namespace

void PhysicsWorld::step(f32 dt, Span<const std::pair<u32, CharacterInput>> inputs) {
    ENGINE_PROFILE_ZONE_NAMED("physics_step");
    if (dt <= 0.0f) return;

#if defined(ENGINE_HAS_BOX3D)
    if (impl_ && b3World_IsValid(impl_->world)) {
        b3World_Step(impl_->world, dt, 4);
    }
#else
    if (impl_) {
        step_fallback_bodies(impl_->bodies, dt);
    }
#endif

    for (CharacterBody& ch : characters_) {
        const CharacterInput in = find_character_input(ch.id, inputs);
        ch.velocity.x = in.wish_velocity.x;
        ch.velocity.z = in.wish_velocity.z;

        if (ch.grounded && in.jump) {
            ch.velocity.y = in.jump_speed;
            ch.grounded = false;
        } else {
            ch.velocity.y += ch.gravity * dt;
        }

        resolve_character_boxes(ch, Vec3{ch.velocity.x * dt, 0.0f, ch.velocity.z * dt});

        ch.position.y += ch.velocity.y * dt;
        ch.grounded = false;

        resolve_character_ground_boxes(ch, static_boxes_);
        resolve_character_heightfield(ch, heightfield_, dt);
    }

    ++tick_index_;
}

PhysicsSnapshot PhysicsWorld::snapshot() const {
    return PhysicsSnapshot{characters_, tick_index_};
}

void PhysicsWorld::restore(const PhysicsSnapshot& snap) {
    characters_ = snap.characters;
    // Characters are append-only and snapshots retain creation order.
    next_char_id_ = characters_.empty() ? 1u : characters_.back().id + 1u;
    tick_index_ = snap.tick_index;
}

u64 PhysicsWorld::state_hash() const noexcept {
    u64 h = foundation::base::fnv1a64_offset_basis;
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

} // namespace engine::physics
