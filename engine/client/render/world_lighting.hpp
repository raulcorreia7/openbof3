#pragma once

// Unified world lighting, weather atmosphere, GI/PBR parameters, and
// dynamic light-direction character cast/contact shadow solver shared across
// 2D sprites, 3D meshes, water surfaces, weather particles, and modernized assets.

#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>

#include <array>

namespace sim {
struct SceneEnvironment;
} // namespace sim

namespace client {

using core::f32;
using core::u32;
using core::usize;
using core::UVec2;
using core::Vec2;
using core::Vec3;
using core::Vec4;

inline constexpr usize kMaxUnifiedLocalLights = 3u;
inline constexpr u32 kLightFlagDetails = 1u;
inline constexpr u32 kLightFlagModernShadows = 2u;
inline constexpr u32 kLightFlagModernLighting = 4u;
inline constexpr u32 kLightFlagHidePaintedShadows = 8u;

struct WeatherAtmosphere {
    WeatherPreset preset = WeatherPreset::Clear;
    f32 intensity = 0.0f;
    f32 wetness = 0.0f;
    f32 overcast = 0.0f;
    f32 water_ripple_strength = 0.0f;
    Vec3 fog_color{0.0f, 0.0f, 0.0f};
    f32 fog_density = 0.0f;
    Vec3 sky_zenith{0.25f, 0.34f, 0.52f};
    Vec3 ground_bounce{0.18f, 0.16f, 0.14f};
};

struct UnifiedLocalLight {
    Vec3 screen_pos{0.5f, 0.5f, 0.0f};
    f32 screen_radius = 0.0f;
    Vec3 linear_color{0.0f, 0.0f, 0.0f};
    f32 intensity = 0.0f;
    bool active = false;
};

struct WorldLightingState {
    WeatherAtmosphere weather{};
    Vec3 sun_direction{0.35f, 0.85f, 0.40f};
    Vec3 sun_color{1.0f, 0.96f, 0.88f};
    f32 sun_intensity = 1.0f;
    Vec3 ambient_color{0.58f, 0.62f, 0.68f};
    f32 hd_mix = 0.0f;
    f32 gi_strength = 0.0f;
    f32 pbr_strength = 0.0f;
    f32 shadow_strength = 0.0f;
    f32 ao_strength = 0.0f;
    f32 anim_time_sec = 0.0f;
    UVec2 viewport{1280u, 720u};
    std::array<UnifiedLocalLight, kMaxUnifiedLocalLights> local_lights{};
    u32 local_light_count = 0u;
    u32 light_flags = 0u;
    f32 base_light_scale = 1.0f;
    f32 light_intensity_scale = 1.0f;
    f32 light_reach_scale = 1.0f;
    f32 shadow_strength_scale = 1.0f;
    LightingQuality rc_quality = LightingQuality::Off;
    f32 contact_strength = 0.0f;
    bool shadows_enabled = false;
    bool has_explicit_shadow_casters = false;
};

struct CharacterShadowProjection {
    Vec2 cast_dir_2d{0.6f, 0.25f};
    f32 cast_length_px = 0.0f;
    f32 cast_opacity = 0.0f;
    f32 contact_opacity = 0.0f;
    Vec3 shadow_tint{0.06f, 0.08f, 0.14f};
    Vec2 secondary_dir_2d{0.0f, 0.0f};
    f32 secondary_length_px = 0.0f;
    f32 secondary_opacity = 0.0f;
    bool has_secondary = false;
};

struct alignas(16) UnifiedSceneHdUniforms {
    Vec4 ambient_hd{};
    Vec4 sun_dir_gain{};
    Vec4 sun_emissive{};
    Vec4 gi_sky_ground{};
    Vec4 gi_bounce_pbr{};
    Vec4 weather_fog{};
    Vec4 water_wet_time{};
    Vec4 viewport_inv{};
    std::array<Vec4, kMaxUnifiedLocalLights> local_pos_rad{};
    std::array<Vec4, kMaxUnifiedLocalLights> local_col_int{};
};

static_assert(sizeof(UnifiedSceneHdUniforms) == 224u, "UnifiedSceneHdUniforms must match std140 layout");

[[nodiscard]] WeatherAtmosphere ResolveWeatherAtmosphere(const sim::SceneEnvironment& env,
                                                         const Hd2dPostConfig& post) noexcept;

[[nodiscard]] WorldLightingState BuildWorldLightingState(const sim::SceneEnvironment& env, const Hd2dPostConfig& post,
                                                         const VisualFxSystem& fx, WeatherParticlePool& pool,
                                                         UVec2 viewport, f32 anim_time_sec) noexcept;

[[nodiscard]] CharacterShadowProjection SolveCharacterShadow(Vec2 foot_screen_px, f32 radius_px, f32 height_px,
                                                             const WorldLightingState& lighting) noexcept;

[[nodiscard]] UnifiedSceneHdUniforms BuildUnifiedSceneHdUniforms(const WorldLightingState& lighting,
                                                                 bool brightmap_active) noexcept;

} // namespace client
