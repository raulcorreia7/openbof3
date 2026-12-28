#include <engine/core/hash.hpp>
#include <engine/core/profile.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace sim {

namespace {

void FnvMixBytes(u64& h, const void* ptr, usize len) noexcept {
    h = core::Fnv1a64Update(h, std::span<const u8>{static_cast<const u8*>(ptr), len});
}

} // namespace

PhysicsWorld::PhysicsWorld() : m_impl(std::make_unique<Impl>()) {}
PhysicsWorld::~PhysicsWorld() = default;
PhysicsWorld::PhysicsWorld(PhysicsWorld&&) noexcept = default;
PhysicsWorld& PhysicsWorld::operator=(PhysicsWorld&&) noexcept = default;

cstr PhysicsWorld::BackendName() noexcept {
#if defined(ENGINE_HAS_BOX3D)
    return "box3d";
#else
    return "fallback";
#endif
}

f32 Heightfield::SampleHeight(f32 x, f32 z) const noexcept {
    if (!Valid()) return 0.0f;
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

Vec3 Heightfield::SampleNormal(f32 x, f32 z) const noexcept {
    if (!Valid()) return Vec3{0.0f, 1.0f, 0.0f};
    const f32 eps = cell_size * kHalfFactor;
    const f32 h_l = SampleHeight(x - eps, z);
    const f32 h_r = SampleHeight(x + eps, z);
    const f32 h_d = SampleHeight(x, z - eps);
    const f32 h_u = SampleHeight(x, z + eps);

    const Vec3 n{h_l - h_r, 2.0f * eps, h_d - h_u};
    const f32 len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return len > kMinNormalLen ? (n / len) : Vec3{0.0f, 1.0f, 0.0f};
}

void PhysicsWorld::SetHeightfield(Heightfield hf) {
    m_heightfield = std::move(hf);
#if defined(ENGINE_HAS_BOX3D)
    if (!m_impl || !b3World_IsValid(m_impl->world)) return;
    if (b3Body_IsValid(m_impl->heightfield_body)) {
        b3DestroyBody(m_impl->heightfield_body);
        m_impl->heightfield_body = b3_nullBodyId;
    }
    if (m_impl->heightfield_data != nullptr) {
        b3DestroyHeightField(m_impl->heightfield_data);
        m_impl->heightfield_data = nullptr;
    }
    if (!m_heightfield.Valid()) return;

    auto [min_it, max_it] = std::ranges::minmax_element(m_heightfield.heights);
    const f32 min_h = *min_it;
    f32 max_h = *max_it;
    if (max_h <= min_h) max_h = min_h + kMinHeightfieldSpan;

    std::vector<f32> hcopy = m_heightfield.heights;
    b3HeightFieldDef hf_def{};
    hf_def.heights = hcopy.data();
    hf_def.materialIndices = nullptr;
    hf_def.scale = {m_heightfield.cell_size, 1.0f, m_heightfield.cell_size};
    hf_def.countX = static_cast<int>(m_heightfield.width);
    hf_def.countZ = static_cast<int>(m_heightfield.depth);
    hf_def.globalMinimumHeight = min_h;
    hf_def.globalMaximumHeight = max_h;
    hf_def.clockwiseWinding = false;

    m_impl->heightfield_data = b3CreateHeightField(&hf_def);
    if (m_impl->heightfield_data != nullptr) {
        b3BodyDef bdef = b3DefaultBodyDef();
        bdef.type = b3_staticBody;
        bdef.position = {m_heightfield.origin.x, m_heightfield.origin.y, m_heightfield.origin.z};
        m_impl->heightfield_body = b3CreateBody(m_impl->world, &bdef);
        b3ShapeDef sdef = b3DefaultShapeDef();
        (void)b3CreateHeightFieldShape(m_impl->heightfield_body, &sdef, m_impl->heightfield_data);
    }
#endif
}

void PhysicsWorld::Step(f32 dt, Span<const std::pair<u32, CharacterInput>> inputs) {
    ENGINE_PROFILE_ZONE_NAMED("physics_step");
    if (dt <= 0.0f) return;

#if defined(ENGINE_HAS_BOX3D)
    if (m_impl && b3World_IsValid(m_impl->world)) {
        b3World_Step(m_impl->world, dt, kSolverSubSteps);
    }
#else
    if (m_impl) {
        StepFallbackBodies(m_impl->bodies, dt);
    }
#endif

    if (m_impl && inputs.size() > PhysicsWorld::Impl::kInputMapThreshold) {
        m_impl->input_map.clear();
        m_impl->input_map.reserve(inputs.size());
        for (const auto& [cid, ci] : inputs) {
            m_impl->input_map.try_emplace(cid, ci);
        }
    }
    const bool use_grid = m_impl && m_static_boxes.size() >= PhysicsWorld::Impl::kBroadphaseThreshold;
    if (use_grid) {
        m_impl->EnsureStaticGridBuilt(m_static_boxes);
    }

    for (CharacterBody& ch : m_characters) {
        CharacterInput in{};
        if (m_impl && inputs.size() > PhysicsWorld::Impl::kInputMapThreshold) {
            if (const auto it = m_impl->input_map.find(ch.id); it != m_impl->input_map.end()) {
                in = it->second;
            }
        } else {
            in = FindCharacterInput(ch.id, inputs);
        }
        ch.velocity.x = in.wish_velocity.x;
        ch.velocity.z = in.wish_velocity.z;

        if (ch.grounded && in.jump) {
            ch.velocity.y = in.jump_speed;
            ch.grounded = false;
        } else {
            ch.velocity.y += ch.gravity * dt;
        }

        const Vec3 move_delta{ch.velocity.x * dt, 0.0f, ch.velocity.z * dt};
        if (use_grid) {
            m_impl->ResolveCharacterBoxes(m_static_boxes, ch, move_delta);
        } else {
            ResolveCharacterBoxes(ch, move_delta);
        }

        ch.position.y += ch.velocity.y * dt;
        ch.grounded = false;

        if (use_grid) {
            m_impl->ResolveCharacterGroundBoxes(m_static_boxes, ch);
        } else {
            ResolveCharacterGroundBoxes(ch, m_static_boxes);
        }
        ResolveCharacterHeightfield(ch, m_heightfield, dt);
    }

    ++m_tick_index;
}

PhysicsSnapshot PhysicsWorld::Snapshot() const {
    PhysicsSnapshot snap{};
    snap.characters = m_characters;
    snap.tick_index = m_tick_index;
    if (m_impl) {
        m_impl->SnapshotRigidBodies(snap.rigid_bodies);
    }
    return snap;
}

void PhysicsWorld::Restore(const PhysicsSnapshot& snap) {
    m_characters = snap.characters;
    // Characters are append-only and snapshots retain creation order.
    m_next_char_id = m_characters.empty() ? 1u : m_characters.back().id + 1u;
    if (m_impl) {
        m_impl->RestoreRigidBodies(snap.rigid_bodies, m_next_box_id);
    }
    m_tick_index = snap.tick_index;
}

u64 PhysicsWorld::StateHash() const noexcept {
    u64 h = core::kFnv1a64OffsetBasis;
    FnvMixBytes(h, &m_tick_index, sizeof(m_tick_index));
    for (const CharacterBody& ch : m_characters) {
        FnvMixBytes(h, &ch.id, sizeof(ch.id));
        FnvMixBytes(h, &ch.position, sizeof(ch.position));
        FnvMixBytes(h, &ch.velocity, sizeof(ch.velocity));
        const u8 g = ch.grounded ? 1u : 0u;
        FnvMixBytes(h, &g, sizeof(g));
    }
    if (m_impl) {
        m_impl->HashRigidBodies(h);
    }
    return h;
}

} // namespace sim
