#include <engine/client/shadow_atlas.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace client {

namespace {

constexpr u32 kCubeFaceCount = 6u;
constexpr f32 kMinPositiveExtent = 0.01f;
constexpr f32 kMinElevationDeg = 1.0f;
constexpr f32 kMaxElevationDeg = 89.0f;
constexpr f32 kLightBackoffScale = 0.5f;
constexpr f32 kDefaultFilterRadiusLow = 1.0f;
constexpr f32 kDefaultFilterRadiusHigh = 1.5f;
constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
constexpr Vec3 kAltUp{0.0f, 0.0f, 1.0f};
constexpr f32 kCollinearThreshold = 0.99f;

constexpr std::array<Vec3, kCubeFaceCount> kCubeDirs{
    Vec3{1.0f, 0.0f, 0.0f},  Vec3{-1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f},
    Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f},  Vec3{0.0f, 0.0f, -1.0f},
};

constexpr std::array<Vec3, kCubeFaceCount> kCubeUps{
    Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f},
    Vec3{0.0f, 0.0f, -1.0f}, Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f},
};

[[nodiscard]] Vec3 SafeUpForDir(Vec3 dir) noexcept {
    return std::abs(math::Dot(dir, kWorldUp)) > kCollinearThreshold ? kAltUp : kWorldUp;
}

[[nodiscard]] Vec4 MakeUvRect(u32 x, u32 y, u32 size, u32 atlas_size) noexcept {
    const f32 inv = atlas_size > 0u ? (1.0f / static_cast<f32>(atlas_size)) : 0.0f;
    return Vec4{
        static_cast<f32>(x) * inv,
        static_cast<f32>(y) * inv,
        static_cast<f32>(size) * inv,
        static_cast<f32>(size) * inv,
    };
}

} // namespace

DirectionalLight MakeDirectionalLightFromAngles(f32 elevation_deg, f32 azimuth_deg, Vec3 radiance_color, f32 intensity,
                                                f32 angular_radius_deg, u32 cascade_count) noexcept {
    DirectionalLight light{};
    light.elevation_deg = std::clamp(std::isfinite(elevation_deg) ? elevation_deg : kDefaultSunElevationDeg,
                                     kMinElevationDeg, kMaxElevationDeg);
    light.azimuth_deg = std::isfinite(azimuth_deg) ? azimuth_deg : kDefaultSunAzimuthDeg;
    const f32 el = math::DegToRad(light.elevation_deg);
    const f32 az = math::DegToRad(light.azimuth_deg);
    const f32 cos_el = math::Cos(el);
    light.direction = math::SafeNormalize(Vec3{cos_el * math::Sin(az), math::Sin(el), cos_el * math::Cos(az)},
                                          Vec3{0.0f, 1.0f, 0.0f});
    light.radiance_color = radiance_color;
    light.intensity = std::max(0.0f, std::isfinite(intensity) ? intensity : 0.0f);
    light.angular_radius_deg = std::max(0.0f, std::isfinite(angular_radius_deg) ? angular_radius_deg : 0.0f);
    light.cascade_count = std::clamp(cascade_count, 1u, kMaxDirectionalCascades);
    return light;
}

ShadowAtlasConfig ResolveShadowAtlasConfig(LightingQuality quality, const rhi::DeviceCapabilities& caps) noexcept {
    ShadowAtlasConfig cfg{};
    const rhi::FeatureTier tier = rhi::ClassifyFeatureTier(caps);
    if (quality == LightingQuality::Off || tier == rhi::FeatureTier::Basic) {
        cfg.enabled = false;
        cfg.atlas_size_px = 0u;
        cfg.sun_tile_size_px = 0u;
        cfg.point_tile_size_px = 0u;
        cfg.max_point_lights = 0u;
        cfg.pcf_mode = ShadowPcfMode::None;
        return cfg;
    }

    cfg.enabled = true;
    switch (quality) {
    case LightingQuality::Off:
        cfg.enabled = false;
        break;
    case LightingQuality::Low:
        cfg.atlas_size_px = kShadowAtlasMinSizePx;
        cfg.sun_tile_size_px = kShadowSunTileLowPx;
        cfg.point_tile_size_px = kShadowPointTileLowPx;
        cfg.max_point_lights = kShadowMaxPointsLow;
        cfg.pcf_mode = ShadowPcfMode::Pcf3x3;
        cfg.filter_radius_texels = kDefaultFilterRadiusLow;
        break;
    case LightingQuality::Medium:
        cfg.atlas_size_px = kShadowAtlasMinSizePx;
        cfg.sun_tile_size_px = kShadowSunTileLowPx;
        cfg.point_tile_size_px = kShadowPointTileLowPx;
        cfg.max_point_lights = kShadowMaxPointsMedium;
        cfg.pcf_mode = ShadowPcfMode::Poisson8;
        cfg.filter_radius_texels = kDefaultShadowFilterRadiusTexels;
        break;
    case LightingQuality::High:
        cfg.atlas_size_px = kShadowAtlasMaxSizePx;
        cfg.sun_tile_size_px = kShadowSunTileHighPx;
        cfg.point_tile_size_px = kShadowPointTileHighPx;
        cfg.max_point_lights = kShadowMaxPointsHigh;
        cfg.pcf_mode = ShadowPcfMode::Poisson8;
        cfg.filter_radius_texels = kDefaultShadowFilterRadiusTexels;
        break;
    case LightingQuality::Ultra:
        cfg.atlas_size_px = kShadowAtlasMaxSizePx;
        cfg.sun_tile_size_px = kShadowSunTileHighPx;
        cfg.point_tile_size_px = kShadowPointTileUltraPx;
        cfg.max_point_lights = kShadowMaxPointsUltra;
        cfg.pcf_mode = ShadowPcfMode::Poisson16;
        cfg.filter_radius_texels = kDefaultFilterRadiusHigh;
        break;
    }

    if (tier == rhi::FeatureTier::Standard) {
        cfg.atlas_size_px = std::min(cfg.atlas_size_px, kShadowAtlasMinSizePx);
        cfg.sun_tile_size_px = std::min(cfg.sun_tile_size_px, kShadowSunTileLowPx);
        cfg.point_tile_size_px = std::min(cfg.point_tile_size_px, kShadowPointTileLowPx);
        cfg.max_point_lights = std::min(cfg.max_point_lights, kShadowMaxPointsMedium);
        if (cfg.pcf_mode == ShadowPcfMode::Poisson16) cfg.pcf_mode = ShadowPcfMode::Poisson8;
    }
    return cfg;
}

Mat4 BuildTexelSnappedOrthoViewProj(Vec3 light_dir, Vec3 focus_center, f32 half_extent, f32 depth_range,
                                    u32 tile_size_px) noexcept {
    const Vec3 dir = math::SafeNormalize(light_dir, kWorldUp);
    const f32 extent = std::max(half_extent, kMinPositiveExtent);
    const f32 range = std::max(depth_range, kMinPositiveExtent);
    const Vec3 eye = focus_center + dir * (range * kLightBackoffScale);
    const Mat4 view = math::LookAt(eye, focus_center, SafeUpForDir(dir));

    Vec3 snapped_center = focus_center;
    if (tile_size_px > 0u) {
        const f32 texel_world = (2.0f * extent) / static_cast<f32>(tile_size_px);
        const Vec3 center_ls = math::TransformPoint(view, focus_center);
        const f32 snapped_x = std::floor(center_ls.x / texel_world) * texel_world;
        const f32 snapped_y = std::floor(center_ls.y / texel_world) * texel_world;
        const f32 dx = snapped_x - center_ls.x;
        const f32 dy = snapped_y - center_ls.y;
        const Mat4 inv_view = math::InverseRigid(view);
        snapped_center = math::TransformPoint(inv_view, Vec3{center_ls.x + dx, center_ls.y + dy, center_ls.z});
    }

    const Vec3 snapped_eye = snapped_center + dir * (range * kLightBackoffScale);
    const Mat4 snapped_view = math::LookAt(snapped_eye, snapped_center, SafeUpForDir(dir));
    const Mat4 proj = math::OrthoZo(-extent, extent, -extent, extent, 0.0f, range);
    return math::Mul(proj, snapped_view);
}

Mat4 BuildPointFaceViewProj(Vec3 position, f32 radius, u32 face_index) noexcept {
    const u32 face = face_index % kCubeFaceCount;
    const f32 safe_far = std::max(radius, kDefaultShadowPointNear + kMinPositiveExtent);
    const Mat4 view = math::LookAt(position, position + kCubeDirs[face], kCubeUps[face]);
    const Mat4 proj =
        math::PerspectiveZo(math::DegToRad(kDefaultShadowPointFovDeg), 1.0f, kDefaultShadowPointNear, safe_far);
    return math::Mul(proj, view);
}

void ShadowAtlas::Reset(const ShadowAtlasConfig& cfg) {
    m_config = cfg;
    if (m_config.enabled) {
        m_config.atlas_size_px = std::clamp(m_config.atlas_size_px, kShadowAtlasMinSizePx, kShadowAtlasMaxSizePx);
    }
    m_tiles.clear();
    m_cursor_x = 0u;
    m_cursor_y = 0u;
    m_shelf_height = 0u;
    m_point_tiles_allocated = 0u;
    m_overflow_count = 0u;
}

bool ShadowAtlas::TryPackTile(u32 tile_size, u32& out_x, u32& out_y) noexcept {
    const u32 atlas = m_config.atlas_size_px;
    if (!m_config.enabled || tile_size == 0u || tile_size > atlas) {
        return false;
    }
    if (m_cursor_x + tile_size > atlas) {
        m_cursor_x = 0u;
        m_cursor_y += m_shelf_height;
        m_shelf_height = 0u;
    }
    if (m_cursor_y + tile_size > atlas) {
        return false;
    }
    out_x = m_cursor_x;
    out_y = m_cursor_y;
    m_cursor_x += tile_size;
    m_shelf_height = std::max(m_shelf_height, tile_size);
    return true;
}

Opt<ShadowTile> ShadowAtlas::AllocateDirectional(u32 light_id, Vec3 light_dir, Vec3 focus_center, f32 half_extent,
                                                 f32 depth_range) {
    u32 tx = 0u;
    u32 ty = 0u;
    if (!TryPackTile(m_config.sun_tile_size_px, tx, ty)) {
        ++m_overflow_count;
        return std::nullopt;
    }

    ShadowTile tile{};
    tile.x = tx;
    tile.y = ty;
    tile.size = m_config.sun_tile_size_px;
    tile.light_id = light_id;
    tile.is_directional = true;
    tile.view_proj = BuildTexelSnappedOrthoViewProj(light_dir, focus_center, half_extent, depth_range, tile.size);
    tile.uv_rect = MakeUvRect(tx, ty, tile.size, m_config.atlas_size_px);
    m_tiles.push_back(tile);
    return tile;
}

u32 ShadowAtlas::AllocateDirectionalCascades(u32 light_id, const DirectionalLight& light, Vec3 focus_center,
                                             f32 depth_range, std::vector<ShadowTile>& out_tiles) {
    if (!light.casts_shadow) return 0u;
    const u32 count = std::clamp(light.cascade_count, 1u, kMaxDirectionalCascades);
    u32 allocated = 0u;
    for (u32 c = 0u; c < count; ++c) {
        const auto tile =
            AllocateDirectional(light_id + c, light.direction, focus_center, light.cascade_splits[c], depth_range);
        if (!tile.has_value()) break;
        out_tiles.push_back(*tile);
        ++allocated;
    }
    return allocated;
}

Opt<ShadowTile> ShadowAtlas::AllocatePointLight(u32 light_id, Vec3 position, f32 radius, u32 face_index) {
    if (m_point_tiles_allocated >= m_config.max_point_lights) {
        ++m_overflow_count;
        return std::nullopt;
    }
    u32 tx = 0u;
    u32 ty = 0u;
    if (!TryPackTile(m_config.point_tile_size_px, tx, ty)) {
        ++m_overflow_count;
        return std::nullopt;
    }

    ShadowTile tile{};
    tile.x = tx;
    tile.y = ty;
    tile.size = m_config.point_tile_size_px;
    tile.light_id = light_id;
    tile.face_index = face_index % kCubeFaceCount;
    tile.is_directional = false;
    tile.view_proj = BuildPointFaceViewProj(position, radius, tile.face_index);
    tile.uv_rect = MakeUvRect(tx, ty, tile.size, m_config.atlas_size_px);
    m_tiles.push_back(tile);
    ++m_point_tiles_allocated;
    return tile;
}

} // namespace client
