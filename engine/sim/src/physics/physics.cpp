#include <engine/base/hash.hpp>
#include <engine/base/profile.hpp>

#include "physics_internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace physics {

namespace {

void fnv_mix_bytes(u64& h, const void* ptr, usize len) noexcept {
    h = core::fnv1a64_update(h, std::span<const u8>{static_cast<const u8*>(ptr), len});
}

} // namespace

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
    const f32 eps = cell_size * kHalfFactor;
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
    const f32 min_h = *min_it;
    f32 max_h = *max_it;
    if (max_h <= min_h) max_h = min_h + kMinHeightfieldSpan;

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

void PhysicsWorld::step(f32 dt, Span<const std::pair<u32, CharacterInput>> inputs) {
    ENGINE_PROFILE_ZONE_NAMED("physics_step");
    if (dt <= 0.0f) return;

#if defined(ENGINE_HAS_BOX3D)
    if (impl_ && b3World_IsValid(impl_->world)) {
        b3World_Step(impl_->world, dt, kSolverSubSteps);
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
    u64 h = core::fnv1a64_offset_basis;
    fnv_mix_bytes(h, &tick_index_, sizeof(tick_index_));
    for (const CharacterBody& ch : characters_) {
        fnv_mix_bytes(h, &ch.id, sizeof(ch.id));
        fnv_mix_bytes(h, &ch.position, sizeof(ch.position));
        fnv_mix_bytes(h, &ch.velocity, sizeof(ch.velocity));
        const u8 g = ch.grounded ? 1u : 0u;
        fnv_mix_bytes(h, &g, sizeof(g));
    }
    return h;
}

} // namespace physics
