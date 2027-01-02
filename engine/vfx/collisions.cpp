#include <engine/vfx/collisions.hpp>

#include <algorithm>
#include <cmath>

namespace vfx {
namespace {

struct ParticleMotion {
    ParticleBlock8& blk;
    usize lane = 0u;
    u32 slot = 0u;
    u32 flags = 0u;
    f32 vx = 0.0f;
    f32 vy = 0.0f;
    f32 vz = 0.0f;
};

[[nodiscard]] f32 Dot3(FVec3 a, FVec3 b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] FVec3 Normalize3(FVec3 v) noexcept {
    const f32 len2 = Dot3(v, v);
    if (len2 <= 1.0e-10f) return FVec3{0.0f, 1.0f, 0.0f};
    const f32 inv = 1.0f / std::sqrt(len2);
    return FVec3{v.x * inv, v.y * inv, v.z * inv};
}

[[nodiscard]] FVec3 Cross3(FVec3 a, FVec3 b) noexcept {
    return FVec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

void RecordContact(ParticlePool& pool, std::span<CollisionEvent> out_events, usize& event_count,
                   const CollisionEvent& ev) noexcept {
    if (event_count >= out_events.size()) return;
    bool punctual = pool.Attr(ev.slot).contact_cooldown == 0u;
    if (punctual && !ev.from_depth) pool.Attr(ev.slot).contact_cooldown = kPunctualCooldownTicks;
    CollisionEvent copy = ev;
    copy.punctual = ev.from_depth ? false : punctual;
    out_events[event_count++] = copy;
}

void StoreVel(ParticleMotion& m) noexcept {
    m.blk.vel_x[m.lane] = ToQ8(m.vx);
    m.blk.vel_y[m.lane] = ToQ8(m.vy);
    m.blk.vel_z[m.lane] = ToQ8(m.vz);
}

void StorePos(ParticleMotion& m, FVec3 p) noexcept {
    m.blk.pos_x[m.lane] = ToQ16(p.x);
    m.blk.pos_y[m.lane] = ToQ16(p.y);
    m.blk.pos_z[m.lane] = ToQ16(p.z);
}

[[nodiscard]] f32 SampleSdf(const SdfVolume& sdf, FVec3 p) noexcept {
    if (!sdf.active || sdf.distances == nullptr || sdf.dim_x < 2u || sdf.dim_y < 2u || sdf.dim_z < 2u) {
        return 1.0e6f;
    }
    const f32 inv = 1.0f / std::max(sdf.voxel_size, 1.0e-4f);
    const f32 fx = (p.x - sdf.origin.x) * inv;
    const f32 fy = (p.y - sdf.origin.y) * inv;
    const f32 fz = (p.z - sdf.origin.z) * inv;
    if (fx < 0.0f || fy < 0.0f || fz < 0.0f || fx >= static_cast<f32>(sdf.dim_x - 1u) ||
        fy >= static_cast<f32>(sdf.dim_y - 1u) || fz >= static_cast<f32>(sdf.dim_z - 1u)) {
        return 1.0e6f;
    }
    const u32 ix = static_cast<u32>(fx);
    const u32 iy = static_cast<u32>(fy);
    const u32 iz = static_cast<u32>(fz);
    const usize idx =
        (static_cast<usize>(iz) * sdf.dim_y + static_cast<usize>(iy)) * sdf.dim_x + static_cast<usize>(ix);
    return sdf.distances[idx];
}

[[nodiscard]] bool TestCapsule(const ActorCapsule& cap, FVec3 pos, FVec3& out_normal, f32& out_pen) noexcept {
    if (!cap.active) return false;
    const f32 cy = std::clamp(pos.y, cap.foot.y, cap.foot.y + cap.height);
    const f32 dx = pos.x - cap.foot.x;
    const f32 dy = pos.y - cy;
    const f32 dz = pos.z - cap.foot.z;
    const f32 dist2 = dx * dx + dy * dy + dz * dz;
    const f32 r = std::max(cap.radius, 1.0e-3f);
    if (dist2 >= r * r) return false;
    const f32 dist = std::sqrt(std::max(dist2, 1.0e-8f));
    out_normal = FVec3{dx / dist, dy / dist, dz / dist};
    out_pen = r - dist;
    return true;
}

bool TryResolveCapsules(std::span<const ActorCapsule, kMaxActorCapsules> capsules, ParticleMotion& m, FVec3 p,
                        ParticlePool& pool, const SurfaceMatrix& surfaces, std::span<CollisionEvent> out_events,
                        usize& event_count) noexcept {
    for (const auto& cap : capsules) {
        FVec3 n{};
        f32 pen = 0.0f;
        if (!TestCapsule(cap, p, n, pen)) continue;
        const auto contact = surfaces.Combine(0.25f, 0.6f, CombineMode::Average, CombineMode::Max, cap.surface);
        const f32 vn = Dot3(FVec3{m.vx, m.vy, m.vz}, n);
        if (vn < 0.0f) {
            const f32 impulse = -(1.0f + contact.restitution) * vn;
            m.vx += n.x * impulse;
            m.vy += n.y * impulse;
            m.vz += n.z * impulse;
        }
        StorePos(m, FVec3{p.x + n.x * pen, p.y + n.y * pen, p.z + n.z * pen});
        StoreVel(m);
        RecordContact(
            pool, out_events, event_count,
            CollisionEvent{
                .slot = m.slot, .pos = p, .normal = n, .incoming_vel = {m.vx, m.vy, m.vz}, .surface = cap.surface});
        return true;
    }
    return false;
}

bool TryResolveWater(const WaterPlane& water, ParticleMotion& m, FVec3 prev_p, FVec3 p, f32 dt_sec, ParticlePool& pool,
                     const SurfaceMatrix& surfaces, std::span<CollisionEvent> out_events, usize& event_count) noexcept {
    if (!water.active || p.x < water.min_x || p.x > water.max_x || p.z < water.min_z || p.z > water.max_z) return false;
    if (!(prev_p.y > water.height && p.y <= water.height)) return false;
    m.blk.flags[m.lane] = SetPackedState(m.flags, ParticleState::Waterborne);
    const f32 damp = std::exp(-surfaces.Get(water.surface).drag * dt_sec);
    m.vx *= damp;
    m.vy = 0.0f;
    m.vz *= damp;
    StoreVel(m);
    m.blk.pos_y[m.lane] = ToQ16(water.height);
    RecordContact(pool, out_events, event_count,
                  CollisionEvent{.slot = m.slot,
                                 .pos = FVec3{p.x, water.height, p.z},
                                 .normal = FVec3{0.0f, 1.0f, 0.0f},
                                 .incoming_vel = {m.vx, m.vy, m.vz},
                                 .surface = water.surface,
                                 .water_crossing = true});
    return true;
}

bool TryResolveGround(const SceneQuery& scene, ParticleMotion& m, FVec3 prev_p, FVec3 p, ParticlePool& pool,
                      const SurfaceMatrix& surfaces, std::span<CollisionEvent> out_events,
                      usize& event_count) noexcept {
    const SurfaceHit hit = scene.SampleGround(p.x, p.z);
    if (!hit.hit) return false;
    if (hit.water_crossing) {
        if (!(prev_p.y > hit.height && p.y <= hit.height)) return false;
        m.blk.flags[m.lane] = SetPackedState(m.flags, ParticleState::Waterborne);
        m.blk.pos_y[m.lane] = ToQ16(hit.height);
        m.blk.vel_y[m.lane] = ToQ8(0.0f);
        RecordContact(pool, out_events, event_count,
                      CollisionEvent{.slot = m.slot,
                                     .pos = FVec3{p.x, hit.height, p.z},
                                     .normal = hit.normal,
                                     .incoming_vel = {m.vx, m.vy, m.vz},
                                     .surface = hit.surface,
                                     .water_crossing = true});
        return true;
    }
    if (p.y > hit.height) return false;

    const auto contact = surfaces.Combine(0.2f, 0.5f, CombineMode::Average, CombineMode::Max, hit.surface);
    const FVec3 incoming{m.vx, m.vy, m.vz};
    const f32 vn = Dot3(incoming, hit.normal);
    if (vn < 0.0f) {
        const f32 j = -(1.0f + contact.restitution) * vn;
        m.vx += hit.normal.x * j;
        m.vy += hit.normal.y * j;
        m.vz += hit.normal.z * j;
        const f32 vt_n = Dot3(FVec3{m.vx, m.vy, m.vz}, hit.normal);
        const FVec3 vt{m.vx - hit.normal.x * vt_n, m.vy - hit.normal.y * vt_n, m.vz - hit.normal.z * vt_n};
        const f32 vt_len = std::sqrt(Dot3(vt, vt));
        if (vt_len > 1.0e-4f) {
            const f32 scale = (vt_len - std::min(vt_len, contact.friction * std::abs(j))) / vt_len;
            m.vx = hit.normal.x * vt_n + vt.x * scale;
            m.vy = hit.normal.y * vt_n + vt.y * scale;
            m.vz = hit.normal.z * vt_n + vt.z * scale;
        }
    }
    const f32 speed2 = m.vx * m.vx + m.vy * m.vy + m.vz * m.vz;
    const f32 tan_theta =
        std::sqrt(std::max(0.0f, 1.0f - hit.normal.y * hit.normal.y)) / std::max(hit.normal.y, 1.0e-3f);
    ParticleState next_state = ParticleState::Airborne;
    if (speed2 < 0.16f && tan_theta <= contact.friction) {
        next_state = ParticleState::Resting;
        m.vx = m.vy = m.vz = 0.0f;
    } else if (std::abs(Dot3(FVec3{m.vx, m.vy, m.vz}, hit.normal)) < 0.25f) {
        next_state = ParticleState::Sliding;
    }
    StorePos(m, FVec3{p.x, hit.height, p.z});
    StoreVel(m);
    m.blk.flags[m.lane] = SetPackedState(m.flags, next_state);
    RecordContact(pool, out_events, event_count,
                  CollisionEvent{.slot = m.slot,
                                 .pos = FVec3{p.x, hit.height, p.z},
                                 .normal = hit.normal,
                                 .incoming_vel = incoming,
                                 .surface = hit.surface});
    return true;
}

bool TryResolveHeroSdf(std::span<const SdfVolume, kMaxHeroSdfs> sdfs, ParticleMotion& m, FVec3 p) noexcept {
    for (const auto& sdf : sdfs) {
        const f32 dist = SampleSdf(sdf, p);
        if (dist > 0.0f) continue;
        const f32 eps = std::max(sdf.voxel_size, 0.05f);
        const FVec3 n = Normalize3(FVec3{
            SampleSdf(sdf, FVec3{p.x + eps, p.y, p.z}) - SampleSdf(sdf, FVec3{p.x - eps, p.y, p.z}),
            SampleSdf(sdf, FVec3{p.x, p.y + eps, p.z}) - SampleSdf(sdf, FVec3{p.x, p.y - eps, p.z}),
            SampleSdf(sdf, FVec3{p.x, p.y, p.z + eps}) - SampleSdf(sdf, FVec3{p.x, p.y, p.z - eps}),
        });
        const f32 vn = Dot3(FVec3{m.vx, m.vy, m.vz}, n);
        if (vn < 0.0f) {
            m.vx -= 1.25f * vn * n.x;
            m.vy -= 1.25f * vn * n.y;
            m.vz -= 1.25f * vn * n.z;
        }
        StorePos(m, FVec3{p.x - n.x * dist, p.y - n.y * dist, p.z - n.z * dist});
        StoreVel(m);
        return true;
    }
    return false;
}

} // namespace

void HeightfieldMap::Init(u32 width, u32 height, f32 cell_size, FVec3 origin) noexcept {
    m_width = width;
    m_height = height;
    m_cell_size = std::max(cell_size, 1.0e-3f);
    m_origin = origin;
    m_heights.assign(static_cast<usize>(width + 1u) * static_cast<usize>(height + 1u), origin.y);
    m_cells.assign(static_cast<usize>(width) * static_cast<usize>(height), CellCollider{});
}

void HeightfieldMap::SetCornerHeight(u32 vx, u32 vz, f32 y) noexcept {
    if (vx > m_width || vz > m_height) return;
    m_heights[static_cast<usize>(vz) * (m_width + 1u) + vx] = y;
}

void HeightfieldMap::SetCell(u32 cx, u32 cz, CellCollider cell) noexcept {
    if (cx >= m_width || cz >= m_height) return;
    m_cells[static_cast<usize>(cz) * m_width + cx] = cell;
}

CellCollider HeightfieldMap::GetCell(u32 cx, u32 cz) const noexcept {
    if (cx >= m_width || cz >= m_height) return {};
    return m_cells[static_cast<usize>(cz) * m_width + cx];
}

f32 HeightfieldMap::CornerHeight(u32 vx, u32 vz) const noexcept {
    vx = std::min(vx, m_width);
    vz = std::min(vz, m_height);
    return m_heights[static_cast<usize>(vz) * (m_width + 1u) + vx];
}

SurfaceHit HeightfieldMap::SampleGround(f32 x, f32 z) const noexcept {
    SurfaceHit hit{};
    if (m_width == 0u || m_height == 0u) return hit;
    const f32 lx = (x - m_origin.x) / m_cell_size;
    const f32 lz = (z - m_origin.z) / m_cell_size;
    if (lx < 0.0f || lz < 0.0f || lx >= static_cast<f32>(m_width) || lz >= static_cast<f32>(m_height)) return hit;
    const u32 cx = static_cast<u32>(lx);
    const u32 cz = static_cast<u32>(lz);
    const f32 u = lx - static_cast<f32>(cx);
    const f32 v = lz - static_cast<f32>(cz);

    const f32 h0 = CornerHeight(cx, cz);
    const f32 h1 = CornerHeight(cx + 1u, cz);
    const f32 h2 = CornerHeight(cx, cz + 1u);
    const f32 h3 = CornerHeight(cx + 1u, cz + 1u);

    // Match PS1 diagonal split (0,1,2) / (1,3,2).
    f32 h = h0;
    FVec3 e1{};
    FVec3 e2{};
    if (u + v <= 1.0f) {
        h = h0 + u * (h1 - h0) + v * (h2 - h0);
        e1 = FVec3{0.0f, h2 - h0, m_cell_size};
        e2 = FVec3{m_cell_size, h1 - h0, 0.0f};
    } else {
        const f32 su = 1.0f - u;
        const f32 sv = 1.0f - v;
        h = h3 + su * (h2 - h3) + sv * (h1 - h3);
        e1 = FVec3{0.0f, h3 - h1, m_cell_size};
        e2 = FVec3{m_cell_size, h3 - h2, 0.0f};
    }
    const CellCollider cell = GetCell(cx, cz);
    const auto surface = static_cast<SurfaceId>(std::min<u8>(cell.surface_id, static_cast<u8>(SurfaceId::Lava)));
    hit.hit = true;
    hit.height = h + static_cast<f32>(cell.riser_height) * 0.0625f;
    hit.normal = Normalize3(Cross3(e1, e2));
    if (hit.normal.y < 0.0f) {
        hit.normal.x = -hit.normal.x;
        hit.normal.y = -hit.normal.y;
        hit.normal.z = -hit.normal.z;
    }
    hit.surface = surface;
    hit.water_crossing = surface == SurfaceId::Water;
    hit.mask = Flags<SurfaceMask>{static_cast<u16>(SurfaceMask::SceneSurface)} |
               (surface == SurfaceId::Water ? Flags<SurfaceMask>{SurfaceMask::Water}
                                            : (surface == SurfaceId::Lava ? Flags<SurfaceMask>{SurfaceMask::Lava}
                                                                          : Flags<SurfaceMask>{SurfaceMask::Solid}));
    return hit;
}

bool HeightfieldMap::IsSegmentOccluded(FVec3 a, FVec3 b, u32 max_taps) const noexcept {
    if (max_taps == 0u || m_width == 0u || m_height == 0u) return false;
    const u32 taps = std::min(max_taps, 8u);
    for (u32 i = 1u; i < taps; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(taps);
        const f32 x = a.x + (b.x - a.x) * t;
        const f32 y = a.y + (b.y - a.y) * t;
        const f32 z = a.z + (b.z - a.z) * t;
        const f32 lx = (x - m_origin.x) / m_cell_size;
        const f32 lz = (z - m_origin.z) / m_cell_size;
        if (lx < 0.0f || lz < 0.0f || lx >= static_cast<f32>(m_width) || lz >= static_cast<f32>(m_height)) continue;
        const CellCollider cell = GetCell(static_cast<u32>(lx), static_cast<u32>(lz));
        if (cell.solid_height > 0u) {
            const f32 top = m_origin.y + static_cast<f32>(cell.solid_height) * 0.25f;
            if (y <= top) return true;
        }
        const SurfaceHit ground = SampleGround(x, z);
        if (ground.hit && !ground.water_crossing && y < ground.height - 0.05f) return true;
    }
    return false;
}

void CollisionSolver::ClearDynamic() noexcept {
    for (auto& c : m_capsules) c.active = 0u;
    m_water.active = 0u;
    for (auto& s : m_sdfs) s.active = 0u;
}

bool CollisionSolver::SetActorCapsule(usize index, const ActorCapsule& capsule) noexcept {
    if (index >= m_capsules.size()) return false;
    m_capsules[index] = capsule;
    return true;
}

bool CollisionSolver::SetHeroSdf(usize index, const SdfVolume& volume) noexcept {
    if (index >= m_sdfs.size()) return false;
    m_sdfs[index] = volume;
    return true;
}

bool CollisionSolver::CheckDepthCrossing(FVec3 prev_pos, FVec3 next_pos, const SceneQuery& scene,
                                         SurfaceHit& out_hit) const noexcept {
    if (!m_cfg.allow_depth_supplement) return false;
    const DepthSample d0 = scene.SampleScreenDepth(prev_pos.x, prev_pos.y, prev_pos.z);
    const DepthSample d1 = scene.SampleScreenDepth(next_pos.x, next_pos.y, next_pos.z);
    if (!d0.valid || !d1.valid) return false; // Absent depth never implies free space.
    const f32 diff0 = d0.linear_depth - prev_pos.z;
    const f32 diff1 = d1.linear_depth - next_pos.z;
    if (!(diff0 > 0.0f && diff1 <= 0.0f)) return false; // Require swept front-crossing.
    const f32 break_guard = kReceiverDepthBreakRatio * std::max(d1.linear_depth, 0.1f);
    if (-diff1 > break_guard) return false; // Rear-wall guard rejects occluded background jumps.
    const FVec3 n = Normalize3(d1.normal);
    if (std::abs(n.z) < kObliqueRejectCos) return false;
    out_hit = SurfaceHit{
        .hit = true,
        .water_crossing = false,
        .from_depth = true,
        .height = next_pos.y,
        .normal = n,
        .surface = SurfaceId::Stone,
        .mask = Flags<SurfaceMask>{SurfaceMask::Solid | SurfaceMask::SceneSurface},
    };
    return true;
}

usize CollisionSolver::Solve(ParticlePool& pool, const SceneQuery& scene, const SurfaceMatrix& surfaces,
                             std::span<CollisionEvent> out_events, f32 dt_sec) noexcept {
    usize event_count = 0u;
    const u32 max_sub = std::clamp(m_cfg.max_substeps, 1u, kDefaultMaxSubsteps);
    const f32 safe_step = 0.5f * std::max(std::min(m_cfg.tau_surface, m_cfg.min_riser_height), 0.05f);

    for (const u32 slot : pool.AliveSlots()) {
        auto& blk = pool.Block(slot / kBlockLanes);
        const usize lane = slot % kBlockLanes;
        const u32 fl = blk.flags[lane];
        if (!UnpackTraits(fl).Has(ParticleTrait::Collides)) continue;
        const ParticleState st = UnpackState(fl);
        if (st == ParticleState::Dead || st == ParticleState::Resting || st == ParticleState::Embedded) continue;

        const f32 dx = FromQ12(blk.prev_dx[lane]);
        const f32 dy = FromQ12(blk.prev_dy[lane]);
        const f32 dz = FromQ12(blk.prev_dz[lane]);
        const FVec3 start{FromQ16(blk.pos_x[lane]) - dx, FromQ16(blk.pos_y[lane]) - dy, FromQ16(blk.pos_z[lane]) - dz};
        const u32 substeps =
            std::clamp(static_cast<u32>(std::ceil(std::sqrt(dx * dx + dy * dy + dz * dz) / safe_step)), 1u, max_sub);

        ParticleMotion m{
            blk, lane, slot, fl, FromQ8(blk.vel_x[lane]), FromQ8(blk.vel_y[lane]), FromQ8(blk.vel_z[lane])};
        for (u32 step = 1u; step <= substeps; ++step) {
            const f32 t0 = static_cast<f32>(step - 1u) / static_cast<f32>(substeps);
            const f32 t1 = static_cast<f32>(step) / static_cast<f32>(substeps);
            const FVec3 prev_p{start.x + dx * t0, start.y + dy * t0, start.z + dz * t0};
            const FVec3 p{start.x + dx * t1, start.y + dy * t1, start.z + dz * t1};
            if (TryResolveCapsules(m_capsules, m, p, pool, surfaces, out_events, event_count)) break;
            if (TryResolveWater(m_water, m, prev_p, p, dt_sec, pool, surfaces, out_events, event_count)) break;
            if (TryResolveGround(scene, m, prev_p, p, pool, surfaces, out_events, event_count)) break;
            if (m_cfg.allow_hero_sdf && TryResolveHeroSdf(m_sdfs, m, p)) break;
            SurfaceHit dh{};
            if (CheckDepthCrossing(prev_p, p, scene, dh)) {
                const f32 vn = Dot3(FVec3{m.vx, m.vy, m.vz}, dh.normal);
                if (vn < 0.0f) {
                    m.vx -= 1.15f * vn * dh.normal.x;
                    m.vy -= 1.15f * vn * dh.normal.y;
                    m.vz -= 1.15f * vn * dh.normal.z;
                    StoreVel(m);
                }
                RecordContact(pool, out_events, event_count,
                              CollisionEvent{.slot = slot,
                                             .pos = p,
                                             .normal = dh.normal,
                                             .incoming_vel = {m.vx, m.vy, m.vz},
                                             .surface = dh.surface,
                                             .from_depth = true});
                break;
            }
        }
    }
    return event_count;
}

} // namespace vfx
