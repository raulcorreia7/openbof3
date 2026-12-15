#include <engine/client/advanced_render.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace engine::client {

namespace {

[[nodiscard]] Vec3 normalize_safe(Vec3 v) noexcept {
    const f32 len_sq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (len_sq <= 1e-12f) return Vec3{0.0f, 1.0f, 0.0f};
    const f32 inv = 1.0f / std::sqrt(len_sq);
    return Vec3{v.x * inv, v.y * inv, v.z * inv};
}

[[nodiscard]] f32 dot3(Vec3 a, Vec3 b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] f32 clamp01(f32 v) noexcept {
    return std::clamp(v, 0.0f, 1.0f);
}

[[nodiscard]] bool sphere_intersects_aabb(Vec3 center, f32 radius, Vec3 bmin, Vec3 bmax) noexcept {
    const f32 cx = std::clamp(center.x, bmin.x, bmax.x);
    const f32 cy = std::clamp(center.y, bmin.y, bmax.y);
    const f32 cz = std::clamp(center.z, bmin.z, bmax.z);
    const f32 dx = center.x - cx;
    const f32 dy = center.y - cy;
    const f32 dz = center.z - cz;
    return (dx * dx + dy * dy + dz * dz) <= (radius * radius);
}

} // namespace

// --- 1. HD-2D Sprite Material & Shading ---

Vec4 shade_hd2d_sprite_pixel(const Hd2dSpriteMaterial& mat, Vec4 palette_rgba, Vec3 world_pos, Vec3 view_dir,
                             Vec3 sun_dir, Vec3 sun_color, Span<const PointLight> local_lights,
                             Vec3 gi_irradiance) noexcept {
    if (palette_rgba.w < mat.alpha_cutout) {
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    }

    const Vec3 albedo{palette_rgba.x, palette_rgba.y, palette_rgba.z};
    const Vec3 n = normalize_safe(mat.normal_world);
    const Vec3 v = normalize_safe(view_dir);
    const Vec3 l_sun = normalize_safe(sun_dir);
    const f32 rough = std::clamp(mat.roughness, 0.05f, 1.0f);
    const f32 spec_exp = 2.0f + (1.0f - rough) * 62.0f;
    const f32 kd = 1.0f - clamp01(mat.metallic) * 0.75f;

    // Directional sunlight + Blinn-Phong specular
    const f32 ndl_sun = std::max(dot3(n, l_sun), 0.0f);
    const Vec3 h_sun = normalize_safe(Vec3{l_sun.x + v.x, l_sun.y + v.y, l_sun.z + v.z});
    const f32 spec_sun = std::pow(std::max(dot3(n, h_sun), 0.0f), spec_exp) * (1.0f - rough * 0.8f);

    Vec3 accum{
        albedo.x * (gi_irradiance.x + sun_color.x * ndl_sun * kd) + sun_color.x * spec_sun,
        albedo.y * (gi_irradiance.y + sun_color.y * ndl_sun * kd) + sun_color.y * spec_sun,
        albedo.z * (gi_irradiance.z + sun_color.z * ndl_sun * kd) + sun_color.z * spec_sun,
    };

    // Clustered local point lights
    for (const PointLight& pl : local_lights) {
        const Vec3 delta{pl.position.x - world_pos.x, pl.position.y - world_pos.y, pl.position.z - world_pos.z};
        const f32 dist_sq = dot3(delta, delta);
        const f32 r_sq = pl.radius * pl.radius;
        if (dist_sq >= r_sq || r_sq <= 1e-6f) continue;
        const f32 dist = std::sqrt(dist_sq);
        const f32 atten = clamp01(1.0f - dist / pl.radius);
        const f32 falloff = atten * atten * pl.intensity;
        const Vec3 l_dir = normalize_safe(delta);
        const f32 ndl = std::max(dot3(n, l_dir), 0.0f);
        accum.x += albedo.x * pl.color.x * ndl * falloff * kd;
        accum.y += albedo.y * pl.color.y * ndl * falloff * kd;
        accum.z += albedo.z * pl.color.z * ndl * falloff * kd;
    }

    // Emissive contribution
    accum.x += mat.emissive_color.x * mat.emissive_intensity;
    accum.y += mat.emissive_color.y * mat.emissive_intensity;
    accum.z += mat.emissive_color.z * mat.emissive_intensity;
    return Vec4{accum.x, accum.y, accum.z, palette_rgba.w};
}

// --- 2. Clustered Forward+ Light Culling ---

void ClusteredLightGrid::cull_lights(const ClusterGridConfig& cfg, Span<const PointLight> lights) {
    config = cfg;
    const usize total_cells = static_cast<usize>(cfg.tiles_x) * cfg.tiles_y * cfg.slices_z;
    cells.assign(total_cells, ClusterCell{});
    light_indices.clear();
    total_assignments = 0u;
    if (total_cells == 0u || lights.empty()) return;

    const Vec3 extent{
        std::max(cfg.world_max.x - cfg.world_min.x, 1e-3f),
        std::max(cfg.world_max.y - cfg.world_min.y, 1e-3f),
        std::max(cfg.world_max.z - cfg.world_min.z, 1e-3f),
    };
    const f32 step_x = extent.x / static_cast<f32>(cfg.tiles_x);
    const f32 step_y = extent.y / static_cast<f32>(cfg.tiles_y);
    const f32 step_z = extent.z / static_cast<f32>(cfg.slices_z);

    // Pass 1: count overlapping lights per cluster (O(lights * touched_clusters), bounded per light AABB).
    for (const PointLight& pl : lights) {
        const i32 min_x =
            std::clamp(static_cast<i32>(std::floor((pl.position.x - pl.radius - cfg.world_min.x) / step_x)), 0,
                       static_cast<i32>(cfg.tiles_x) - 1);
        const i32 max_x =
            std::clamp(static_cast<i32>(std::floor((pl.position.x + pl.radius - cfg.world_min.x) / step_x)), 0,
                       static_cast<i32>(cfg.tiles_x) - 1);
        const i32 min_y =
            std::clamp(static_cast<i32>(std::floor((pl.position.y - pl.radius - cfg.world_min.y) / step_y)), 0,
                       static_cast<i32>(cfg.tiles_y) - 1);
        const i32 max_y =
            std::clamp(static_cast<i32>(std::floor((pl.position.y + pl.radius - cfg.world_min.y) / step_y)), 0,
                       static_cast<i32>(cfg.tiles_y) - 1);
        const i32 min_z =
            std::clamp(static_cast<i32>(std::floor((pl.position.z - pl.radius - cfg.world_min.z) / step_z)), 0,
                       static_cast<i32>(cfg.slices_z) - 1);
        const i32 max_z =
            std::clamp(static_cast<i32>(std::floor((pl.position.z + pl.radius - cfg.world_min.z) / step_z)), 0,
                       static_cast<i32>(cfg.slices_z) - 1);

        for (i32 z = min_z; z <= max_z; ++z) {
            for (i32 y = min_y; y <= max_y; ++y) {
                for (i32 x = min_x; x <= max_x; ++x) {
                    const Vec3 bmin{cfg.world_min.x + static_cast<f32>(x) * step_x,
                                    cfg.world_min.y + static_cast<f32>(y) * step_y,
                                    cfg.world_min.z + static_cast<f32>(z) * step_z};
                    const Vec3 bmax{bmin.x + step_x, bmin.y + step_y, bmin.z + step_z};
                    if (sphere_intersects_aabb(pl.position, pl.radius, bmin, bmax)) {
                        const usize idx = (static_cast<usize>(z) * cfg.tiles_y + static_cast<usize>(y)) * cfg.tiles_x +
                                          static_cast<usize>(x);
                        ++cells[idx].count;
                        ++total_assignments;
                    }
                }
            }
        }
    }

    // Prefix sum offsets into flat contiguous light_indices buffer
    u32 running = 0u;
    for (ClusterCell& cell : cells) {
        cell.offset = running;
        running += cell.count;
        cell.count = 0u; // reused as write cursor in Pass 2
    }
    light_indices.resize(total_assignments);

    // Pass 2: scatter light indices
    for (u32 li = 0u; li < static_cast<u32>(lights.size()); ++li) {
        const PointLight& pl = lights[li];
        const i32 min_x =
            std::clamp(static_cast<i32>(std::floor((pl.position.x - pl.radius - cfg.world_min.x) / step_x)), 0,
                       static_cast<i32>(cfg.tiles_x) - 1);
        const i32 max_x =
            std::clamp(static_cast<i32>(std::floor((pl.position.x + pl.radius - cfg.world_min.x) / step_x)), 0,
                       static_cast<i32>(cfg.tiles_x) - 1);
        const i32 min_y =
            std::clamp(static_cast<i32>(std::floor((pl.position.y - pl.radius - cfg.world_min.y) / step_y)), 0,
                       static_cast<i32>(cfg.tiles_y) - 1);
        const i32 max_y =
            std::clamp(static_cast<i32>(std::floor((pl.position.y + pl.radius - cfg.world_min.y) / step_y)), 0,
                       static_cast<i32>(cfg.tiles_y) - 1);
        const i32 min_z =
            std::clamp(static_cast<i32>(std::floor((pl.position.z - pl.radius - cfg.world_min.z) / step_z)), 0,
                       static_cast<i32>(cfg.slices_z) - 1);
        const i32 max_z =
            std::clamp(static_cast<i32>(std::floor((pl.position.z + pl.radius - cfg.world_min.z) / step_z)), 0,
                       static_cast<i32>(cfg.slices_z) - 1);

        for (i32 z = min_z; z <= max_z; ++z) {
            for (i32 y = min_y; y <= max_y; ++y) {
                for (i32 x = min_x; x <= max_x; ++x) {
                    const Vec3 bmin{cfg.world_min.x + static_cast<f32>(x) * step_x,
                                    cfg.world_min.y + static_cast<f32>(y) * step_y,
                                    cfg.world_min.z + static_cast<f32>(z) * step_z};
                    const Vec3 bmax{bmin.x + step_x, bmin.y + step_y, bmin.z + step_z};
                    if (sphere_intersects_aabb(pl.position, pl.radius, bmin, bmax)) {
                        const usize idx = (static_cast<usize>(z) * cfg.tiles_y + static_cast<usize>(y)) * cfg.tiles_x +
                                          static_cast<usize>(x);
                        ClusterCell& cell = cells[idx];
                        light_indices[cell.offset + cell.count] = li;
                        ++cell.count;
                    }
                }
            }
        }
    }
}

u32 ClusteredLightGrid::cluster_index_for_pos(Vec3 world_pos) const noexcept {
    if (cells.empty()) return 0u;
    const f32 nx =
        clamp01((world_pos.x - config.world_min.x) / std::max(config.world_max.x - config.world_min.x, 1e-3f));
    const f32 ny =
        clamp01((world_pos.y - config.world_min.y) / std::max(config.world_max.y - config.world_min.y, 1e-3f));
    const f32 nz =
        clamp01((world_pos.z - config.world_min.z) / std::max(config.world_max.z - config.world_min.z, 1e-3f));
    const u32 x = std::min(static_cast<u32>(nx * static_cast<f32>(config.tiles_x)), config.tiles_x - 1u);
    const u32 y = std::min(static_cast<u32>(ny * static_cast<f32>(config.tiles_y)), config.tiles_y - 1u);
    const u32 z = std::min(static_cast<u32>(nz * static_cast<f32>(config.slices_z)), config.slices_z - 1u);
    return (z * config.tiles_y + y) * config.tiles_x + x;
}

Span<const u32> ClusteredLightGrid::lights_for_cluster(u32 cluster_idx) const noexcept {
    if (cluster_idx >= cells.size()) return {};
    const ClusterCell& cell = cells[cluster_idx];
    return Span<const u32>{light_indices.data() + cell.offset, cell.count};
}

// --- 3. Tier 1 Compute Radiance Cascades GI ---

void RadianceCascadesSolver::solve(const RadianceCascadesConfig& cfg, Span<const PointLight> lights,
                                   Span<const Vec4> emissives) {
    config = cfg;
    const u32 num_c = std::max<u32>(cfg.num_cascades, 1u);
    cascade_irradiance.resize(num_c);

    const f32 span_x = std::max(cfg.world_max.x - cfg.world_min.x, 1e-3f);
    const f32 span_z = std::max(cfg.world_max.z - cfg.world_min.z, 1e-3f);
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
                Vec3 rad{0.02f, 0.025f, 0.035f}; // subtle ambient sky bounce

                for (const PointLight& pl : lights) {
                    const Vec3 d{pl.position.x - probe_pos.x, pl.position.y - probe_pos.y, pl.position.z - probe_pos.z};
                    const f32 d2 = dot3(d, d);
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
                        rad.y += w * 0.85f;
                        rad.z += w * 0.65f;
                    }
                }

                // Far-to-near cascade merge
                if (c + 1u < num_c) {
                    const u32 c_px = std::max<u32>(cfg.base_probes_x >> (c + 1u), 1u);
                    const u32 c_pz = std::max<u32>(cfg.base_probes_y >> (c + 1u), 1u);
                    const u32 parent_x = std::min(gx / 2u, c_px - 1u);
                    const u32 parent_z = std::min(gz / 2u, c_pz - 1u);
                    const Vec3 far_rad = cascade_irradiance[c + 1u][static_cast<usize>(parent_z) * c_px + parent_x];
                    rad.x = rad.x * 0.65f + far_rad.x * 0.35f;
                    rad.y = rad.y * 0.65f + far_rad.y * 0.35f;
                    rad.z = rad.z * 0.65f + far_rad.z * 0.35f;
                }

                grid[static_cast<usize>(gz) * px + gx] = rad;
            }
        }
    }
}

Vec3 RadianceCascadesSolver::sample_irradiance(Vec3 world_pos) const noexcept {
    if (cascade_irradiance.empty() || cascade_irradiance[0].empty()) {
        return Vec3{0.0f};
    }
    const u32 px = std::max<u32>(config.base_probes_x, 1u);
    const u32 pz = std::max<u32>(config.base_probes_y, 1u);
    const f32 u =
        clamp01((world_pos.x - config.world_min.x) / std::max(config.world_max.x - config.world_min.x, 1e-3f));
    const f32 v =
        clamp01((world_pos.z - config.world_min.z) / std::max(config.world_max.z - config.world_min.z, 1e-3f));
    const u32 gx = std::min(static_cast<u32>(u * static_cast<f32>(px)), px - 1u);
    const u32 gz = std::min(static_cast<u32>(v * static_cast<f32>(pz)), pz - 1u);
    return cascade_irradiance[0][static_cast<usize>(gz) * px + gx];
}

// --- 4. Tier 2 Hardware RTX Ray Queries ---

RayQueryHit trace_ray_query(Vec3 origin, Vec3 dir, f32 max_t, Span<const SceneOccluder> occluders) noexcept {
    const Vec3 d = normalize_safe(dir);
    RayQueryHit best;
    best.t = max_t;

    for (const SceneOccluder& occ : occluders) {
        f32 tmin = 0.001f;
        f32 tmax = best.t;
        Vec3 hit_n{0.0f, 1.0f, 0.0f};

        const std::array<f32, 3> o{origin.x, origin.y, origin.z};
        const std::array<f32, 3> dv{d.x, d.y, d.z};
        const std::array<f32, 3> bmin{occ.aabb_min.x, occ.aabb_min.y, occ.aabb_min.z};
        const std::array<f32, 3> bmax{occ.aabb_max.x, occ.aabb_max.y, occ.aabb_max.z};

        bool intersects = true;
        for (usize axis = 0u; axis < 3u; ++axis) {
            if (std::abs(dv[axis]) < 1e-7f) {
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

Vec3 evaluate_rtx_lighting(Vec3 world_pos, Vec3 normal, Vec3 view_dir, Vec3 sun_dir, Vec3 sun_color,
                           const RtxConfig& rtx, Span<const SceneOccluder> occluders, Vec3 base_gi) noexcept {
    const Vec3 n = normalize_safe(normal);
    const Vec3 l = normalize_safe(sun_dir);
    const Vec3 v = normalize_safe(view_dir);

    f32 sun_vis = 1.0f;
    if (rtx.rt_shadows) {
        const RayQueryHit shadow_hit = trace_ray_query(world_pos, l, 128.0f, occluders);
        if (shadow_hit.hit) sun_vis = 0.0f;
    }

    const f32 ndl = std::max(dot3(n, l), 0.0f) * sun_vis;
    Vec3 out{
        base_gi.x + sun_color.x * ndl,
        base_gi.y + sun_color.y * ndl,
        base_gi.z + sun_color.z * ndl,
    };

    if (rtx.rt_reflections) {
        const f32 ndv = dot3(n, v);
        const Vec3 refl = normalize_safe(Vec3{2.0f * ndv * n.x - v.x, 2.0f * ndv * n.y - v.y, 2.0f * ndv * n.z - v.z});
        const RayQueryHit refl_hit = trace_ray_query(world_pos, refl, 64.0f, occluders);
        if (refl_hit.hit) {
            out.x += refl_hit.albedo.x * refl_hit.reflectivity;
            out.y += refl_hit.albedo.y * refl_hit.reflectivity;
            out.z += refl_hit.albedo.z * refl_hit.reflectivity;
        }
    }

    if (rtx.rt_assisted_gi) {
        const RayQueryHit bounce = trace_ray_query(world_pos, n, 32.0f, occluders);
        if (bounce.hit) {
            out.x += bounce.albedo.x * 0.25f;
            out.y += bounce.albedo.y * 0.25f;
            out.z += bounce.albedo.z * 0.25f;
        }
    }
    return out;
}

// --- 5. Mod-Injectable Slang Post Passes ---

void ModPostPassRegistry::register_pass(ModPostPassDesc desc) {
    for (ModPostPassDesc& existing : passes) {
        if (existing.id == desc.id) {
            existing = std::move(desc);
            return;
        }
    }
    passes.push_back(std::move(desc));
}

bool ModPostPassRegistry::unregister_pass(StrId id) {
    return std::erase_if(passes, [id](const ModPostPassDesc& p) { return p.id == id; }) > 0u;
}

std::vector<const ModPostPassDesc*> ModPostPassRegistry::ordered_enabled_passes() const {
    std::vector<const ModPostPassDesc*> out;
    for (const ModPostPassDesc& p : passes) {
        if (p.enabled) out.push_back(&p);
    }
    std::ranges::stable_sort(out, [](const ModPostPassDesc* a, const ModPostPassDesc* b) {
        if (a->priority != b->priority) return a->priority < b->priority;
        return a->id.hash < b->id.hash;
    });
    return out;
}

Expected<usize, Str> build_advanced_hd2d_pipeline(FrameGraph& fg, rhi::Device& device, const AdvancedHd2dScene& scene,
                                                  const ModPostPassRegistry& mod_passes,
                                                  slang::ShaderCache& shader_cache) {
    const FGResourceHandle light_grid =
        fg.create_texture(rhi::TextureDesc{16u, 9u, 1u, rhi::TextureFormat::RGBA16Float, "clustered_light_grid"});
    const FGResourceHandle gi_field =
        fg.create_texture(rhi::TextureDesc{64u, 64u, 1u, rhi::TextureFormat::RGBA16Float, "gi_irradiance_field"});
    const FGResourceHandle hdr_target =
        fg.create_texture(rhi::TextureDesc{1280u, 720u, 1u, rhi::TextureFormat::RGBA16Float, "hd2d_hdr"});

    // Pass 1: Clustered Forward+ Light Culling Compute
    fg.add_pass(FGPassDesc{
        "ClusteredLightCull",
        {{light_grid, FGAccess::Write}},
        false,
        [pso = scene.light_cull_pso, count = std::max<u32>(scene.light_count, 1u)](rhi::Device& dev,
                                                                                   rhi::CommandListHandle cmd) {
            dev.cmd_bind_pipeline(cmd, pso);
            dev.cmd_dispatch(cmd, (count + 63u) / 64u, 1u, 1u);
        },
    });

    // Pass 2: Tier 1 Compute Radiance Cascades GI OR live-toggled Tier 2 Hardware RTX RayQuery
    const bool use_rtx = (scene.gi_tier == GiTier::HardwareRtx) && device.supports_ray_queries();
    fg.add_pass(FGPassDesc{
        use_rtx ? "HardwareRtxRayQueryGI" : "RadianceCascadesGI",
        {{light_grid, FGAccess::Read}, {gi_field, FGAccess::Write}},
        false,
        [use_rtx, rc_pso = scene.radiance_cascades_pso, rtx_pso = scene.rtx_rayquery_pso](rhi::Device& dev,
                                                                                          rhi::CommandListHandle cmd) {
            dev.cmd_bind_pipeline(cmd, use_rtx ? rtx_pso : rc_pso);
            dev.cmd_dispatch(cmd, use_rtx ? 16u : 8u, use_rtx ? 9u : 8u, 1u);
        },
    });

    // Pass 3: HD-2D Forward+ Terrain + Depth-Sorted Sprites + AgX HDR Tone-Mapping
    const auto enabled_mods = mod_passes.ordered_enabled_passes();
    fg.add_pass(FGPassDesc{
        "Hd2dForwardPlusAgx",
        {{light_grid, FGAccess::Read}, {gi_field, FGAccess::Read}, {hdr_target, FGAccess::Write}},
        enabled_mods.empty(),
        [&fg, hdr_target, pso = scene.base_scene.agx_pipeline](rhi::Device& dev, rhi::CommandListHandle cmd) {
            const std::array<rhi::TextureHandle, 1> targets{fg.physical_texture(hdr_target)};
            dev.cmd_begin_pass(
                cmd, rhi::RenderPassDesc{"Hd2dForwardPlusAgx", targets, {}, true, Vec4{0.02f, 0.02f, 0.04f, 1.0f}});
            dev.cmd_bind_pipeline(cmd, pso);
            dev.cmd_draw(cmd, 3u, 1u);
            dev.cmd_end_pass(cmd);
        },
    });

    // Pass 4..N: Mod-Injectable Slang Post Passes in priority order
    FGResourceHandle prev_target = hdr_target;
    usize injected = 0u;
    for (usize i = 0u; i < enabled_mods.size(); ++i) {
        const ModPostPassDesc* mp = enabled_mods[i];
        const slang::ShaderCompileRequest req{mp->id, mp->source_path, mp->source_code, "ps_main",
                                              slang::ShaderTarget::NullIR};
        const auto compiled = shader_cache.compile_or_load(req);
        if (!compiled.has_value()) {
            return std::unexpected(compiled.error());
        }
        const rhi::PipelineHandle mod_pso =
            device.create_pipeline(rhi::PipelineDesc{mp->id, compiled->content_hash, mp->source_path});
        const FGResourceHandle out_target =
            fg.create_texture(rhi::TextureDesc{1280u, 720u, 1u, rhi::TextureFormat::RGBA8Unorm, mp->source_path});
        const bool is_final = (i + 1u == enabled_mods.size());
        fg.add_pass(FGPassDesc{
            "ModPostPass:" + mp->source_path,
            {{prev_target, FGAccess::Read}, {out_target, FGAccess::Write}},
            is_final,
            [&fg, out_target, mod_pso](rhi::Device& dev, rhi::CommandListHandle cmd) {
                const std::array<rhi::TextureHandle, 1> targets{fg.physical_texture(out_target)};
                dev.cmd_begin_pass(cmd, rhi::RenderPassDesc{"ModPostPass", targets, {}, false, Vec4{0.0f}});
                dev.cmd_bind_pipeline(cmd, mod_pso);
                dev.cmd_draw(cmd, 3u, 1u);
                dev.cmd_end_pass(cmd);
            },
        });
        prev_target = out_target;
        ++injected;
    }

    return injected;
}

} // namespace engine::client
