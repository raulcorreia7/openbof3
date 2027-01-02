#pragma once

#include <limits>

// Unified world lighting, weather atmosphere, GI/PBR parameters, and
// dynamic light-direction character cast/contact shadow solver shared across
// 2D sprites, 3D meshes, water surfaces, weather particles, and modernized assets.

#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/shader_contracts.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>

namespace sim {
struct SceneEnvironment;
} // namespace sim

namespace client {

using core::f32;
using core::u32;
using core::u64;
using core::usize;
using core::UVec2;
using core::Vec2;
using core::Vec3;
using core::Vec4;

inline constexpr usize kMaxUnifiedLocalLights = gfx::kMaxUnifiedLocalLightsContract;
static_assert(kMaxUnifiedLocalLights == 64u);
inline constexpr usize kMaxSmoothedShadowEntities = 256u;
inline constexpr usize kMaxWingRevealEntities = 256u;
inline constexpr f32 kDefaultShadowSmoothTauSec = 1.0f / 30.0f;
inline constexpr f32 kShadowIsoYScale = 0.52f;
inline constexpr f32 kDefaultShadowCutDistancePx = 48.0f;
inline constexpr f32 kDefaultWingRevealDurationSec = 0.35f;
inline constexpr u32 kLightFlagDetails = 1u;
inline constexpr u32 kLightFlagModernShadows = 2u;
inline constexpr u32 kLightFlagModernLighting = 4u;
inline constexpr u32 kLightFlagHidePaintedShadows = 8u;
inline constexpr u32 kLightFlagPaletteBlend = 16u;

struct WorldCameraAnchor {
    Vec2 world_xz{0.0f, 0.0f};
    Vec2 world_span{0.0f, 0.0f};
    Vec2 right_xz{1.0f, 0.0f};
    Vec2 forward_xz{0.0f, -1.0f};
    bool valid = false;
};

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

struct SurfaceBiomeDesc {
    Vec2 water_current_dir{0.80f, 0.35f};
    f32 water_current_speed = 1.0f;
    f32 refraction_strength = 0.008f;
    f32 caustic_intensity = 0.35f;
    f32 foam_intensity = 0.30f;
    f32 mist_density = 0.0f;
    f32 mist_drift_speed = 0.25f;
    f32 particle_curl_strength = 0.18f;
};

// Shared by projected triangles, billboards and retained world meshes.
struct alignas(16) LightCameraUniforms {
    Vec4 eye_near{};
    Vec4 right_half_focal{};
    Vec4 up_half_focal{};
    Vec4 forward_far{};
};

struct UnifiedLocalLight {
    Vec4 world_pos_rad{};
    Vec3 screen_pos{0.5f, 0.5f, 0.0f};
    f32 screen_radius = 0.0f;
    Vec3 linear_color{0.0f, 0.0f, 0.0f};
    f32 intensity = 0.0f;
    LightPriorityTier priority = LightPriorityTier::PersistentWorld;
    bool casts_shadow = false;
    bool active = false;
};

struct WorldLightingState {
    WeatherAtmosphere weather{};
    SurfaceBiomeDesc surface_biome{};
    Vec3 sun_direction{0.35f, 0.85f, 0.40f};
    Vec3 sun_color{1.0f, 0.96f, 0.88f};
    f32 sun_intensity = 1.0f;
    Vec3 ambient_color{0.66f, 0.61f, 0.54f};
    Vec3 palette_balance{0.0f};
    f32 hd_mix = 0.0f;
    f32 gi_strength = 0.0f;
    f32 pbr_strength = 0.0f;
    f32 shadow_strength = 0.0f;
    f32 ao_strength = 0.0f;
    f32 anim_time_sec = 0.0f;
    UVec2 viewport{1280u, 720u};
    LightCameraUniforms light_camera{};
    std::array<UnifiedLocalLight, kMaxUnifiedLocalLights> local_lights{};
    u32 local_light_count = 0u;
    u32 light_flags = 0u;
    f32 base_light_scale = 1.0f;
    f32 light_intensity_scale = 1.0f;
    f32 light_reach_scale = 1.0f;
    f32 shadow_strength_scale = 1.0f;
    LightingQuality rc_quality = LightingQuality::Off;
    f32 contact_strength = 0.0f;
    OcclusionRevealParams occlusion_reveal{};
    f32 continuity_ambient_scale = 1.0f;
    f32 continuity_shadow_opacity = 1.0f;
    f32 continuity_water_intensity = 1.0f;
    f32 continuity_grade_strength = 1.0f;
    WorldCameraAnchor camera_anchor{};
    bool shadows_enabled = false;
    bool is_interior = false;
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
    Vec4 occlusion_reveal{};  // x=mode(0..7), y=wall_opacity, z=rim_intensity, w=edge_softness
    Vec4 material_meta{};     // x=normal (0 absent, 1 XYZ, 2 XY), y=has_orm, z=has_emissive, w=packed_receiver_flags
    Vec4 battle_occlusion{};  // x=is_battle, y=battle_side(0/1/2), z=focus_u, w=focus_v
    Vec4 continuity_params{}; // x=ambient_scale, y=water_intensity, z=grade_strength, w=shadow_opacity
    LightCameraUniforms light_camera{};
};

static_assert(offsetof(UnifiedSceneHdUniforms, light_camera) == 2240u);
static_assert(sizeof(UnifiedSceneHdUniforms) == 2304u, "UnifiedSceneHdUniforms must match std140 layout");
static_assert(alignof(UnifiedSceneHdUniforms) == 16u);
static_assert(offsetof(UnifiedSceneHdUniforms, local_pos_rad) == 128u);
static_assert(offsetof(UnifiedSceneHdUniforms, local_col_int) == 1152u);
static_assert(offsetof(UnifiedSceneHdUniforms, occlusion_reveal) == 2176u);

class ShadowTemporalSmoother {
public:
    void Reset() noexcept;

    [[nodiscard]] CharacterShadowProjection Smooth(u64 entity_id, Vec2 foot_screen_px,
                                                   const CharacterShadowProjection& target, f32 dt_sec,
                                                   f32 tau_sec = kDefaultShadowSmoothTauSec,
                                                   f32 cut_distance_px = kDefaultShadowCutDistancePx,
                                                   UVec2 viewport = {0u, 0u}) noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept;

private:
    struct Entry {
        u64 entity_id = 0u;
        Vec2 last_foot_px{};
        CharacterShadowProjection state{};
        u64 last_use_tick = 0u;
        bool active = false;
    };

    std::array<Entry, kMaxSmoothedShadowEntities> m_entries{};
    u64 m_tick = 0u;
};

struct WingRevealResult {
    f32 alpha = 1.0f;
    f32 rgb_scale = 1.0f;
    bool revealed = true;
};

[[nodiscard]] f32 ComputeWidescreenWingAlpha(f32 ndc_x, f32 viewport_aspect, bool staged_wing_actor,
                                             bool already_revealed, f32 dt_sec) noexcept;

class WidescreenWingRevealTracker {
public:
    void ResetForSceneCut() noexcept;

    [[nodiscard]] WingRevealResult Evaluate(u64 draw_id, f32 ndc_x, f32 viewport_aspect, bool staged_wing_actor,
                                            f32 dt_sec) noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept;

private:
    struct Entry {
        u64 draw_id = 0u;
        f32 current_alpha = 0.0f;
        f32 start_alpha = 0.0f;
        f32 reveal_t = 0.0f;
        u64 last_use_tick = 0u;
        bool revealed = false;
        bool active = false;
    };

    std::array<Entry, kMaxWingRevealEntities> m_entries{};
    u64 m_tick = 0u;
};

[[nodiscard]] WorldCameraAnchor BuildWorldCameraAnchor(Vec3 target, Vec3 right, Vec3 forward, f32 distance,
                                                       f32 half_focal_x, f32 half_focal_y) noexcept;

[[nodiscard]] Vec2 ReconstructWorldSurfaceXZ(Vec2 screen_uv, f32 depth, const WorldCameraAnchor& anchor) noexcept;

[[nodiscard]] WeatherAtmosphere ResolveWeatherAtmosphere(const sim::SceneEnvironment& env,
                                                         const Hd2dPostConfig& post) noexcept;

[[nodiscard]] WorldLightingState BuildWorldLightingState(const sim::SceneEnvironment& env, const Hd2dPostConfig& post,
                                                         const VisualFxSystem& fx, WeatherParticlePool& pool,
                                                         UVec2 viewport, f32 anim_time_sec,
                                                         const internal::WorldCameraBasis* camera = nullptr) noexcept;

[[nodiscard]] Vec2 ProjectSunShadow(Vec3 sun_direction, const WorldCameraAnchor& camera) noexcept;

[[nodiscard]] CharacterShadowProjection SolveCharacterShadow(Vec2 foot_screen_px, f32 radius_px, f32 height_px,
                                                             const WorldLightingState& lighting,
                                                             f32 support_depth = 0.0f) noexcept;

struct ShadowCameraView {
    Vec3 eye{0.0f, 0.0f, 12.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 forward{0.0f, 0.0f, -1.0f};
    f32 focal_x = 1.6f;
    f32 focal_y = 2.133333f;
    f32 near_plane = 0.05f;
    f32 far_plane = 128.0f;
    f32 caster_near = std::numeric_limits<f32>::max();
};

[[nodiscard]] UnifiedSceneHdUniforms BuildUnifiedSceneHdUniforms(const WorldLightingState& lighting,
                                                                 bool brightmap_active) noexcept;

[[nodiscard]] gfx::ShadowCascadeHostUniforms BuildShadowCascadeHostUniforms(const ShadowCameraView& cam,
                                                                            const WorldLightingState& lighting,
                                                                            u32 atlas_resolution, bool enabled,
                                                                            bool use_poisson = true) noexcept;

} // namespace client
