#pragma once

// Deterministic directional sun and point-light shadow atlas tile allocator
// with texel-snapped light-space matrices, PCF/Poisson config, and LightingQuality gating.

#include <engine/base/math.hpp>
#include <engine/base/scalars.hpp>
#include <engine/client/hd2d_post.hpp>
#include <engine/rhi/types.hpp>

#include <array>
#include <vector>

namespace client {

using core::f32;
using core::Opt;
using core::Span;
using core::u32;
using core::u8;

inline constexpr u32 kMaxDirectionalCascades = 4u;
inline constexpr u32 kDefaultDirectionalCascadeCount = 2u;
inline constexpr f32 kDefaultSunElevationDeg = 45.0f;
inline constexpr f32 kDefaultSunAzimuthDeg = 35.0f;
inline constexpr f32 kDefaultSunIntensity = 3.0f;
inline constexpr f32 kDefaultSunAngularRadiusDeg = 0.53f;
inline constexpr f32 kDefaultCascadeSplit0 = 16.0f;
inline constexpr f32 kDefaultCascadeSplit1 = 48.0f;
inline constexpr f32 kDefaultCascadeSplit2 = 128.0f;
inline constexpr f32 kDefaultCascadeSplit3 = 256.0f;
inline constexpr Vec3 kDefaultSunRadianceColor{1.0f, 0.96f, 0.90f};
inline constexpr u32 kShadowAtlasMinSizePx = 1024u;
inline constexpr u32 kShadowAtlasMaxSizePx = 2048u;
inline constexpr u32 kShadowSunTileLowPx = 512u;
inline constexpr u32 kShadowSunTileHighPx = 1024u;
inline constexpr u32 kShadowPointTileLowPx = 256u;
inline constexpr u32 kShadowPointTileHighPx = 256u;
inline constexpr u32 kShadowPointTileUltraPx = 512u;
inline constexpr u32 kShadowMaxPointsLow = 2u;
inline constexpr u32 kShadowMaxPointsMedium = 4u;
inline constexpr u32 kShadowMaxPointsHigh = 8u;
inline constexpr u32 kShadowMaxPointsUltra = 12u;
inline constexpr f32 kDefaultShadowBias = 0.0015f;
inline constexpr f32 kDefaultShadowNormalBias = 0.02f;
inline constexpr f32 kDefaultShadowFilterRadiusTexels = 1.25f;
inline constexpr f32 kDefaultShadowPointFovDeg = 90.0f;
inline constexpr f32 kDefaultShadowPointNear = 0.1f;

struct DirectionalLight {
    Vec3 direction{0.0f, 1.0f, 0.0f}; // unit vector toward the light source
    f32 elevation_deg = kDefaultSunElevationDeg;
    f32 azimuth_deg = kDefaultSunAzimuthDeg;
    Vec3 radiance_color = kDefaultSunRadianceColor;
    f32 intensity = kDefaultSunIntensity;
    f32 angular_radius_deg = kDefaultSunAngularRadiusDeg;
    u32 cascade_count = kDefaultDirectionalCascadeCount;
    std::array<f32, kMaxDirectionalCascades> cascade_splits{
        kDefaultCascadeSplit0,
        kDefaultCascadeSplit1,
        kDefaultCascadeSplit2,
        kDefaultCascadeSplit3,
    };
    bool casts_shadow = true;
};

// Constructs a normalized DirectionalLight from elevation and azimuth angles in degrees.
[[nodiscard]] DirectionalLight
MakeDirectionalLightFromAngles(f32 elevation_deg, f32 azimuth_deg, Vec3 radiance_color, f32 intensity,
                               f32 angular_radius_deg = kDefaultSunAngularRadiusDeg,
                               u32 cascade_count = kDefaultDirectionalCascadeCount) noexcept;

enum class ShadowPcfMode : u8 {
    None = 0,
    Pcf3x3,
    Poisson8,
    Poisson16,
};

struct ShadowAtlasConfig {
    bool enabled = false;
    u32 atlas_size_px = kShadowAtlasMinSizePx;
    u32 sun_tile_size_px = kShadowSunTileLowPx;
    u32 point_tile_size_px = kShadowPointTileLowPx;
    u32 max_point_lights = kShadowMaxPointsMedium;
    ShadowPcfMode pcf_mode = ShadowPcfMode::Poisson8;
    f32 bias = kDefaultShadowBias;
    f32 normal_bias = kDefaultShadowNormalBias;
    f32 filter_radius_texels = kDefaultShadowFilterRadiusTexels;
};

struct ShadowTile {
    u32 x = 0u;
    u32 y = 0u;
    u32 size = 0u;
    u32 light_id = 0u;
    u32 face_index = 0u;
    bool is_directional = false;
    Mat4 view_proj{1.0f};
    Vec4 uv_rect{0.0f}; // x: u0, y: v0, z: u_size, w: v_size
};

// Resolves shadow atlas dimensions, tile budgets, and PCF mode gated by LightingQuality and DeviceCapabilities.
[[nodiscard]] ShadowAtlasConfig ResolveShadowAtlasConfig(LightingQuality quality,
                                                         const rhi::DeviceCapabilities& caps) noexcept;

// Builds a texel-snapped orthographic light-space view-projection matrix to eliminate shadow shimmering.
[[nodiscard]] Mat4 BuildTexelSnappedOrthoViewProj(Vec3 light_dir, Vec3 focus_center, f32 half_extent, f32 depth_range,
                                                  u32 tile_size_px) noexcept;

// Builds a perspective view-projection matrix for one face (0..5) of a point-light shadow tile.
[[nodiscard]] Mat4 BuildPointFaceViewProj(Vec3 position, f32 radius, u32 face_index) noexcept;

class ShadowAtlas {
public:
    ShadowAtlas() = default;

    void Reset(const ShadowAtlasConfig& cfg);

    [[nodiscard]] Opt<ShadowTile> AllocateDirectional(u32 light_id, Vec3 light_dir, Vec3 focus_center, f32 half_extent,
                                                      f32 depth_range);
    [[nodiscard]] u32 AllocateDirectionalCascades(u32 light_id, const DirectionalLight& light, Vec3 focus_center,
                                                  f32 depth_range, std::vector<ShadowTile>& out_tiles);
    [[nodiscard]] Opt<ShadowTile> AllocatePointLight(u32 light_id, Vec3 position, f32 radius, u32 face_index = 0u);

    [[nodiscard]] const ShadowAtlasConfig& Config() const noexcept { return m_config; }
    [[nodiscard]] Span<const ShadowTile> Tiles() const noexcept { return m_tiles; }
    [[nodiscard]] u32 AllocatedCount() const noexcept { return static_cast<u32>(m_tiles.size()); }
    [[nodiscard]] u32 AllocatedPointCount() const noexcept { return m_point_tiles_allocated; }
    [[nodiscard]] u32 OverflowCount() const noexcept { return m_overflow_count; }
    [[nodiscard]] bool Overflowed() const noexcept { return m_overflow_count > 0u; }

private:
    [[nodiscard]] bool TryPackTile(u32 tile_size, u32& out_x, u32& out_y) noexcept;

    ShadowAtlasConfig m_config{};
    std::vector<ShadowTile> m_tiles;
    u32 m_cursor_x = 0u;
    u32 m_cursor_y = 0u;
    u32 m_shelf_height = 0u;
    u32 m_point_tiles_allocated = 0u;
    u32 m_overflow_count = 0u;
};

} // namespace client
