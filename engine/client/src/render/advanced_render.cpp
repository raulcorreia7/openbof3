#include <engine/client/advanced_render.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

inline constexpr f32 kMinWorldSpan = 1e-3f;
inline constexpr f32 kMinRadiusSq = 1e-6f;
inline constexpr Vec3 kUp{0.0f, 1.0f, 0.0f};

[[nodiscard]] f32 distance_sq_to_tile(f32 center, f32 origin, f32 step, i32 tile) noexcept {
    const f32 low = origin + static_cast<f32>(tile) * step;
    const f32 delta = center - std::clamp(center, low, low + step);
    return delta * delta;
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
    const Vec3 n = math::safe_normalize(mat.normal_world, kUp);
    const Vec3 v = math::safe_normalize(view_dir, kUp);
    const Vec3 l_sun = math::safe_normalize(sun_dir, kUp);
    const f32 rough = std::clamp(mat.roughness, 0.05f, 1.0f);
    const f32 spec_exp = 2.0f + (1.0f - rough) * 62.0f;
    const f32 kd = 1.0f - math::saturate(mat.metallic) * 0.75f;

    // Directional sunlight + Blinn-Phong specular
    const f32 ndl_sun = std::max(math::dot(n, l_sun), 0.0f);
    const Vec3 h_sun = math::safe_normalize(l_sun + v, kUp);
    const f32 spec_sun = std::pow(std::max(math::dot(n, h_sun), 0.0f), spec_exp) * (1.0f - rough * 0.8f);

    Vec3 accum{
        albedo.x * (gi_irradiance.x + sun_color.x * ndl_sun * kd) + sun_color.x * spec_sun,
        albedo.y * (gi_irradiance.y + sun_color.y * ndl_sun * kd) + sun_color.y * spec_sun,
        albedo.z * (gi_irradiance.z + sun_color.z * ndl_sun * kd) + sun_color.z * spec_sun,
    };

    // Clustered local point lights
    for (const PointLight& pl : local_lights) {
        const Vec3 delta{pl.position.x - world_pos.x, pl.position.y - world_pos.y, pl.position.z - world_pos.z};
        const f32 dist_sq = math::dot(delta, delta);
        const f32 r_sq = pl.radius * pl.radius;
        if (dist_sq >= r_sq || r_sq <= kMinRadiusSq) continue;
        const f32 dist = std::sqrt(dist_sq);
        const f32 atten = math::saturate(1.0f - dist / pl.radius);
        const f32 falloff = atten * atten * pl.intensity;
        const Vec3 l_dir = math::safe_normalize(delta, kUp);
        const f32 ndl = std::max(math::dot(n, l_dir), 0.0f);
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

void apply_brightmap_emissive(Hd2dSpriteMaterial& mat, const BrightmapImage& img, f32 intensity_scale) noexcept {
    apply_brightmap_emissive(mat.emissive_color, mat.emissive_intensity, img, intensity_scale);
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
        std::max(cfg.world_max.x - cfg.world_min.x, kMinWorldSpan),
        std::max(cfg.world_max.y - cfg.world_min.y, kMinWorldSpan),
        std::max(cfg.world_max.z - cfg.world_min.z, kMinWorldSpan),
    };
    const f32 step_x = extent.x / static_cast<f32>(cfg.tiles_x);
    const f32 step_y = extent.y / static_cast<f32>(cfg.tiles_y);
    const f32 step_z = extent.z / static_cast<f32>(cfg.slices_z);

    // Both passes need identical intersections. Reuse each slice and row distance across its tiles.
    const auto visit = [&](const PointLight& pl, auto&& accept) {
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

        const f32 radius_sq = pl.radius * pl.radius;
        for (i32 z = min_z; z <= max_z; ++z) {
            const f32 dz = distance_sq_to_tile(pl.position.z, cfg.world_min.z, step_z, z);
            if (dz > radius_sq) continue;
            for (i32 y = min_y; y <= max_y; ++y) {
                const f32 dy = distance_sq_to_tile(pl.position.y, cfg.world_min.y, step_y, y);
                if (dy + dz > radius_sq) continue;
                const usize row = (static_cast<usize>(z) * cfg.tiles_y + static_cast<usize>(y)) * cfg.tiles_x;
                for (i32 x = min_x; x <= max_x; ++x) {
                    const f32 dx = distance_sq_to_tile(pl.position.x, cfg.world_min.x, step_x, x);
                    if (dx + dy + dz <= radius_sq) accept(cells[row + static_cast<usize>(x)]);
                }
            }
        }
    };
    for (const PointLight& pl : lights) {
        visit(pl, [&](ClusterCell& cell) {
            ++cell.count;
            ++total_assignments;
        });
    }

    // Prefix sum offsets into flat contiguous light_indices buffer
    u32 running = 0u;
    for (ClusterCell& cell : cells) {
        cell.offset = running;
        running += cell.count;
        cell.count = 0u; // reused as write cursor in Pass 2
    }
    light_indices.resize(total_assignments);

    for (u32 li = 0u; li < static_cast<u32>(lights.size()); ++li) {
        visit(lights[li], [&](ClusterCell& cell) { light_indices[cell.offset + cell.count++] = li; });
    }
}

u32 ClusteredLightGrid::cluster_index_for_pos(Vec3 world_pos) const noexcept {
    if (cells.empty()) return 0u;
    const f32 nx = math::saturate((world_pos.x - config.world_min.x) /
                                  std::max(config.world_max.x - config.world_min.x, kMinWorldSpan));
    const f32 ny = math::saturate((world_pos.y - config.world_min.y) /
                                  std::max(config.world_max.y - config.world_min.y, kMinWorldSpan));
    const f32 nz = math::saturate((world_pos.z - config.world_min.z) /
                                  std::max(config.world_max.z - config.world_min.z, kMinWorldSpan));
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

} // namespace client
