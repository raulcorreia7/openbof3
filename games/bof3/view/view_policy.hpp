#pragma once

// Unified EnhancementPolicy and shared value PODs for the Plane 4 View Adapter
// (bof3::view). Governs all four planes under one switch so strict --vanilla
// bypass disables every non-retail extension simultaneously.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <sdk/game_api.hpp>
#include <vector>

namespace bof3::view {

using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr f32 kCellWorldSize = 1.0f;
inline constexpr f32 kGroundContactTolerance = 0.12f;
inline constexpr f32 kHeightUnitScale = 1.0f / 64.0f;
inline constexpr u32 kSimulationHz = 60u;
inline constexpr f32 kFixedTickSeconds = 1.0f / kSimulationHz;
inline constexpr f64 kFixedTickSecondsF64 = 1.0 / kSimulationHz;
inline constexpr f64 kMaxFrameAccumulatorSeconds = 0.25;
inline constexpr u32 kDefaultShadowMapResolution = 2048u;
inline constexpr u32 kDefaultShadowCascadeCount = 3u;
inline constexpr u32 kMaxShadowCascadeCount = 4u;
inline constexpr f32 kDefaultShadowPcfRadius = 1.5f;
inline constexpr f32 kDefaultNormalOffsetBias = 0.035f;
inline constexpr f32 kDefaultSlopeDepthBias = 0.0025f;
inline constexpr f32 kDefaultConstantDepthBias = 0.0005f;
inline constexpr f32 kDefaultMaxDragonGeneEmissive = 0.45f;
inline constexpr u32 kDefaultTargetRefreshHz = 120u;

struct EnhancementPolicy {
    bool widescreen = true;
    bool hd_lighting = true;
    bool sprite_composition = true;
    bool mod_hooks = true;
    bool i18n = true;
    bool rmlui_overlay = true;
    bool extended_limits = true;
    bool cascaded_shadows = true;
    bool contact_ao_capsules = true;
    bool suppress_painted_ovals = true;
    bool pbr_materials = true;
    bool subtick_interpolation = true;
    bool low_gpu_fishing_fallback = false;

    u32 shadow_map_resolution = kDefaultShadowMapResolution;
    u32 shadow_cascade_count = kDefaultShadowCascadeCount;
    f32 shadow_pcf_radius = kDefaultShadowPcfRadius;
    f32 shadow_normal_offset_bias = kDefaultNormalOffsetBias;
    f32 shadow_slope_depth_bias = kDefaultSlopeDepthBias;
    u32 target_refresh_hz = kDefaultTargetRefreshHz;

    [[nodiscard]] constexpr bool IsVanilla() const noexcept {
        return !widescreen && !hd_lighting && !sprite_composition && !mod_hooks && !i18n && !rmlui_overlay &&
               !extended_limits && !cascaded_shadows && !contact_ao_capsules && !suppress_painted_ovals &&
               !pbr_materials && !subtick_interpolation;
    }

    [[nodiscard]] constexpr bool operator==(const EnhancementPolicy&) const noexcept = default;
};

inline constexpr EnhancementPolicy kVanillaPolicy{
    .widescreen = false,
    .hd_lighting = false,
    .sprite_composition = false,
    .mod_hooks = false,
    .i18n = false,
    .rmlui_overlay = false,
    .extended_limits = false,
    .cascaded_shadows = false,
    .contact_ao_capsules = false,
    .suppress_painted_ovals = false,
    .pbr_materials = false,
    .subtick_interpolation = false,
    .low_gpu_fishing_fallback = false,
    .shadow_map_resolution = 0u,
    .shadow_cascade_count = 0u,
    .shadow_pcf_radius = 0.0f,
    .shadow_normal_offset_bias = 0.0f,
    .shadow_slope_depth_bias = 0.0f,
    .target_refresh_hz = 60u,
};

inline constexpr EnhancementPolicy kEnhancedPolicy{};

[[nodiscard]] constexpr EnhancementPolicy EnhancementPolicyForMode(bool vanilla) noexcept {
    return vanilla ? kVanillaPolicy : kEnhancedPolicy;
}

struct Float4 {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
    f32 w = 0.0f;

    [[nodiscard]] constexpr bool operator==(const Float4&) const noexcept = default;
};

// Column-major 4x4 float matrix matching shader std140 / GLM layout.
struct Mat4F32 {
    std::array<f32, 16u> m{
        1.0f, 0.0f, 0.0f, 0.0f, // col 0
        0.0f, 1.0f, 0.0f, 0.0f, // col 1
        0.0f, 0.0f, 1.0f, 0.0f, // col 2
        0.0f, 0.0f, 0.0f, 1.0f, // col 3
    };

    [[nodiscard]] constexpr bool operator==(const Mat4F32&) const noexcept = default;
};

enum class SurfaceMaterialKind : u8 {
    Terrain = 0u,
    RaisedProp = 1u,
    Water = 2u,
    ChrysmCrystal = 3u,
    DragonGene = 4u,
    SpriteBillboard = 5u,
};

struct SurfaceMaterialSpec {
    SurfaceMaterialKind kind = SurfaceMaterialKind::Terrain;
    sdk::ColorRGBA srgb_albedo{0.72f, 0.72f, 0.72f, 1.0f};
    sdk::Float3 linear_albedo{0.48f, 0.48f, 0.48f};
    f32 roughness = 0.72f;
    f32 metalness = 0.0f;
    f32 ao = 1.0f;
    sdk::Float3 emissive_rgb{0.0f, 0.0f, 0.0f};
    f32 emissive_intensity = 0.0f;
    f32 fresnel_sheen = 0.0f;
    f32 ior = 1.50f;
    f32 wrap_diffuse = 0.0f;
    f32 reactivity = 0.0f;
    u64 albedo_tex_id = 0u;
    u64 normal_tex_id = 0u;
    u64 orm_tex_id = 0u;
    u64 emissive_tex_id = 0u;
    u8 render_class = static_cast<u8>(sdk::RenderClass::Terrain);
    u8 draw_meta_flags = sdk::kDrawMetaFlagNoBloom;
};

// Per-vertex orthonormal MikkTSpace-style tangent frame paired 1:1 with sdk::MeshVertex.
struct PbrVertexTangent {
    Float4 tangent_and_sign{1.0f, 0.0f, 0.0f, 1.0f}; // xyz = unit T, w = bitangent sign (+1 or -1)
    sdk::Float3 bitangent{0.0f, 0.0f, 1.0f};         // B = w * cross(N, T)
};

enum class VisualActorRole : u8 {
    PartyMember = 0u,
    FieldNpc = 1u,
    BattleEnemy = 2u,
    BattleBoss = 3u,
    FishingActor = 4u,
    FishingLure = 5u,
    FishingFish = 6u,
};

struct ActorVisualSnapshot {
    u64 entity_id = 0u;
    u32 slot = 0u;
    u32 character_id = 0u;
    VisualActorRole role = VisualActorRole::FieldNpc;
    bool visible = true;
    bool grounded = true;
    bool mirror_x = false;
    bool is_dragon_form = false;
    u8 dragon_form_id = 0u;
    u8 facing = 0u;
    u16 scene_record_id = 0u;
    u16 anim_script_id = 0u;
    u16 anim_pc = 0u;
    Opt<u32> route_ticks{};
    Opt<u32> panel_index{};
    sdk::Float2 pose_scale{1.0f, 1.0f};
    bool walking = false;
    bool scripted_actor = false;
    bool unscaled = false;
    sdk::Float3 position{0.0f, 0.0f, 0.0f};
    f32 ground_y = 0.0f;
    f32 half_width = 0.45f;
    f32 half_height = 0.90f;
    u64 sprite_key_hash = 0u;
    u64 texture_id = 0u;
    u64 palette_id = 0u;
    u16 palette_row = 0u;
    u16 joint_u = 0u;
    u16 joint_v = 0u;
    u16 joint_size = 32u;
    u32 area_id = 0u;
    sdk::ColorRGBA tint{1.0f, 1.0f, 1.0f, 1.0f};
};

struct SpellImpact {
    u32 ability_id;
    u32 caster_slot;
    u32 target_slot;
};

struct SpellPresentation {
    u64 start_tick = 0u;
    std::vector<SpellImpact> hits{};
    std::vector<ActorVisualSnapshot> prior_actors{};
};

struct SceneActorStateSnapshot {
    u64 tick = 0u;
    u64 cut_epoch = 0u;
    u32 area_id = 0u;
    sdk::Float3 camera_target{0.0f, 0.0f, 0.0f};
    static constexpr sdk::Float3 kDefaultAngles{-0.52f, 0.0f, 0.785398f};
    static constexpr f32 kDefaultDistance = 12.0f;
    sdk::Float3 camera_angles = kDefaultAngles;
    f32 camera_distance = kDefaultDistance;
    static constexpr f32 kDefaultFocalPixels = 256.0f;
    f32 camera_focal_pixels = kDefaultFocalPixels;
    std::vector<ActorVisualSnapshot> actors{};
    // Transient visuals only. Snapshot rebuilds on cuts or restores start empty.
    SpellPresentation spells{};
};

} // namespace bof3::view
