#include <engine/client/advanced_render.hpp>

#include <algorithm>
#include <array>

namespace client {

namespace {

inline constexpr f32 kMinWorldSpan = 1e-3f;
inline constexpr f32 kRayDirEps = 1e-7f;
inline constexpr f32 kRayMinT = 0.001f;
inline constexpr usize kAxisCount = 3u;
inline constexpr Vec3 kAmbientSkyBounce{0.02f, 0.025f, 0.035f};
inline constexpr f32 kEmissiveBounceG = 0.85f;
inline constexpr f32 kEmissiveBounceB = 0.65f;
inline constexpr f32 kNearCascadeWeight = 0.65f;
inline constexpr f32 kFarCascadeWeight = 0.35f;
inline constexpr f32 kAssistedGiBounceScale = 0.25f;
inline constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};

} // namespace

// --- 3. Tier 1 Compute Radiance Cascades GI ---

void RadianceCascadesSolver::Solve(const RadianceCascadesConfig& cfg, Span<const PointLight> lights,
                                   Span<const Vec4> emissives) {
    config = cfg;
    const u32 num_c = std::max<u32>(cfg.num_cascades, 1u);
    cascade_irradiance.resize(num_c);

    const f32 span_x = std::max(cfg.world_max.x - cfg.world_min.x, kMinWorldSpan);
    const f32 span_z = std::max(cfg.world_max.z - cfg.world_min.z, kMinWorldSpan);
    const f32 mid_y = 0.5f * (cfg.world_min.y + cfg.world_max.y);

    // Build cascades from coarsest (far) down to finest (near), merging far irradiance into near probes.
    for (i32 ci = static_cast<i32>(num_c) - 1; ci >= 0; --ci) {
        const auto c = static_cast<u32>(ci);
        const u32 px = std::max<u32>(cfg.base_probes_x >> c, 1u);
        const u32 pz = std::max<u32>(cfg.base_probes_y >> c, 1u);
        auto& grid = cascade_irradiance[c];
        grid.assign(static_cast<usize>(px) * pz, Vec3{0.0f});

        const f32 cell_x = span_x / static_cast<f32>(px);
        const f32 cell_z = span_z / static_cast<f32>(pz);
        const f32 reach = std::max(cell_x, cell_z) * static_cast<f32>(1u << (c + 1u));
        const f32 reach_sq = reach * reach;

        for (u32 gz = 0u; gz < pz; ++gz) {
            for (u32 gx = 0u; gx < px; ++gx) {
                const Vec3 probe_pos{
                    cfg.world_min.x + (static_cast<f32>(gx) + 0.5f) * cell_x,
                    mid_y,
                    cfg.world_min.z + (static_cast<f32>(gz) + 0.5f) * cell_z,
                };
                Vec3 rad = kAmbientSkyBounce; // subtle ambient sky bounce

                for (const PointLight& pl : lights) {
                    const Vec3 d{pl.position.x - probe_pos.x, pl.position.y - probe_pos.y, pl.position.z - probe_pos.z};
                    const f32 d2 = math::Dot(d, d);
                    const f32 eff_r = std::max(pl.radius, reach);
                    if (d2 >= eff_r * eff_r) continue;
                    const f32 atten = 1.0f / (1.0f + d2 * 0.08f);
                    const f32 contrib = atten * pl.intensity * 0.25f;
                    rad.x += pl.color.x * contrib;
                    rad.y += pl.color.y * contrib;
                    rad.z += pl.color.z * contrib;
                }

                for (const Vec4& em : emissives) {
                    const f32 dx = em.x - probe_pos.x;
                    const f32 dz = em.z - probe_pos.z;
                    const f32 d2 = dx * dx + dz * dz;
                    if (d2 < reach_sq) {
                        const f32 w = em.w / (1.0f + d2 * 0.1f);
                        rad.x += w;
                        rad.y += w * kEmissiveBounceG;
                        rad.z += w * kEmissiveBounceB;
                    }
                }

                // Far-to-near cascade merge
                if (c + 1u < num_c) {
                    const u32 c_px = std::max<u32>(cfg.base_probes_x >> (c + 1u), 1u);
                    const u32 c_pz = std::max<u32>(cfg.base_probes_y >> (c + 1u), 1u);
                    const u32 parent_x = std::min(gx / 2u, c_px - 1u);
                    const u32 parent_z = std::min(gz / 2u, c_pz - 1u);
                    const Vec3 far_rad = cascade_irradiance[c + 1u][static_cast<usize>(parent_z) * c_px + parent_x];
                    rad.x = rad.x * kNearCascadeWeight + far_rad.x * kFarCascadeWeight;
                    rad.y = rad.y * kNearCascadeWeight + far_rad.y * kFarCascadeWeight;
                    rad.z = rad.z * kNearCascadeWeight + far_rad.z * kFarCascadeWeight;
                }

                grid[static_cast<usize>(gz) * px + gx] = rad;
            }
        }
    }
}

Vec3 RadianceCascadesSolver::SampleIrradiance(Vec3 world_pos) const noexcept {
    if (cascade_irradiance.empty() || cascade_irradiance[0].empty()) {
        return Vec3{0.0f};
    }
    const u32 px = std::max<u32>(config.base_probes_x, 1u);
    const u32 pz = std::max<u32>(config.base_probes_y, 1u);
    const f32 u = math::Saturate((world_pos.x - config.world_min.x) /
                                 std::max(config.world_max.x - config.world_min.x, kMinWorldSpan));
    const f32 v = math::Saturate((world_pos.z - config.world_min.z) /
                                 std::max(config.world_max.z - config.world_min.z, kMinWorldSpan));
    const u32 gx = std::min(static_cast<u32>(u * static_cast<f32>(px)), px - 1u);
    const u32 gz = std::min(static_cast<u32>(v * static_cast<f32>(pz)), pz - 1u);
    return cascade_irradiance[0][static_cast<usize>(gz) * px + gx];
}

// --- 4. Tier 2 Hardware RTX Ray Queries ---

RayQueryHit TraceRayQuery(Vec3 origin, Vec3 dir, f32 max_t, Span<const SceneOccluder> occluders) noexcept {
    const Vec3 d = math::SafeNormalize(dir, kUp);
    RayQueryHit best;
    best.t = max_t;

    for (const SceneOccluder& occ : occluders) {
        f32 tmin = kRayMinT;
        f32 tmax = best.t;
        Vec3 hit_n{0.0f, 1.0f, 0.0f};

        const std::array<f32, kAxisCount> o{origin.x, origin.y, origin.z};
        const std::array<f32, kAxisCount> dv{d.x, d.y, d.z};
        const std::array<f32, kAxisCount> bmin{occ.aabb_min.x, occ.aabb_min.y, occ.aabb_min.z};
        const std::array<f32, kAxisCount> bmax{occ.aabb_max.x, occ.aabb_max.y, occ.aabb_max.z};

        bool intersects = true;
        for (usize axis = 0u; axis < kAxisCount; ++axis) {
            if (NearZero(dv[axis], kRayDirEps)) {
                if (o[axis] < bmin[axis] || o[axis] > bmax[axis]) {
                    intersects = false;
                    break;
                }
            } else {
                const f32 inv_d = 1.0f / dv[axis];
                f32 t0 = (bmin[axis] - o[axis]) * inv_d;
                f32 t1 = (bmax[axis] - o[axis]) * inv_d;
                f32 sign = -1.0f;
                if (t0 > t1) {
                    std::swap(t0, t1);
                    sign = 1.0f;
                }
                if (t0 > tmin) {
                    tmin = t0;
                    hit_n = Vec3{axis == 0u ? sign : 0.0f, axis == 1u ? sign : 0.0f, axis == 2u ? sign : 0.0f};
                }
                tmax = std::min(tmax, t1);
                if (tmax < tmin) {
                    intersects = false;
                    break;
                }
            }
        }
        if (intersects && tmin < best.t) {
            best.hit = true;
            best.t = tmin;
            best.normal = hit_n;
            best.albedo = occ.albedo;
            best.reflectivity = occ.reflectivity;
        }
    }
    return best;
}

Vec3 EvaluateRtxLighting(Vec3 world_pos, Vec3 normal, Vec3 view_dir, Vec3 sun_dir, Vec3 sun_color, const RtxConfig& rtx,
                         Span<const SceneOccluder> occluders, Vec3 base_gi) noexcept {
    const Vec3 n = math::SafeNormalize(normal, kUp);
    const Vec3 l = math::SafeNormalize(sun_dir, kUp);
    const Vec3 v = math::SafeNormalize(view_dir, kUp);

    f32 sun_vis = 1.0f;
    if (rtx.rt_shadows) {
        const RayQueryHit shadow_hit = TraceRayQuery(world_pos, l, 128.0f, occluders);
        if (shadow_hit.hit) sun_vis = 0.0f;
    }

    const f32 ndl = std::max(math::Dot(n, l), 0.0f) * sun_vis;
    Vec3 out{
        base_gi.x + sun_color.x * ndl,
        base_gi.y + sun_color.y * ndl,
        base_gi.z + sun_color.z * ndl,
    };

    if (rtx.rt_reflections) {
        const f32 ndv = math::Dot(n, v);
        const Vec3 refl = math::SafeNormalize(2.0f * ndv * n - v, kUp);
        const RayQueryHit refl_hit = TraceRayQuery(world_pos, refl, 64.0f, occluders);
        if (refl_hit.hit) {
            out.x += refl_hit.albedo.x * refl_hit.reflectivity;
            out.y += refl_hit.albedo.y * refl_hit.reflectivity;
            out.z += refl_hit.albedo.z * refl_hit.reflectivity;
        }
    }

    if (rtx.rt_assisted_gi) {
        const RayQueryHit bounce = TraceRayQuery(world_pos, n, 32.0f, occluders);
        if (bounce.hit) {
            out.x += bounce.albedo.x * kAssistedGiBounceScale;
            out.y += bounce.albedo.y * kAssistedGiBounceScale;
            out.z += bounce.albedo.z * kAssistedGiBounceScale;
        }
    }
    return out;
}

} // namespace client
