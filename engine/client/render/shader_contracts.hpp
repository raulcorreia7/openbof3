#pragma once

// Canonical std140 UBO and surface-flag contracts shared between C++ renderers
// and the 6-module Cooperative Slang 2026 shader architecture:
//   frame_context.slang, scene_surface.slang, lighting_budget.slang,
//   water_surface.slang, stylized_shading.slang, combat_aura_fx.slang.
// Pure game-agnostic engine types with compile-time std140 layout verification.

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <type_traits>

namespace client::gfx {

using core::f32;
using core::i32;
using core::u32;
using core::usize;

// Orthogonal surface bitflags shared with scene_surface.slang.
inline constexpr u32 kSurfaceFlagReceiver = 1u << 0u;
inline constexpr u32 kSurfaceFlagCaster = 1u << 1u;
inline constexpr u32 kSurfaceFlagWater = 1u << 2u;
inline constexpr u32 kSurfaceFlagWorldEmit = 1u << 3u;
inline constexpr u32 kSurfaceFlagSpellEmit = 1u << 4u;
inline constexpr u32 kSurfaceFlagUi = 1u << 5u;
inline constexpr u32 kSurfaceFlagGlassFacet = 1u << 6u;
inline constexpr u32 kSurfaceFlagRaised = 1u << 7u;

// Signed actor height encoding range for RGBA8_UNORM SurfaceAux.g (1-row exact precision).
inline constexpr f32 kMinActorHeightRows = -32.0f;
inline constexpr f32 kMaxActorHeightRows = 223.0f;

// Budget flags shared with lighting_budget.slang.
inline constexpr u32 kBudgetFlagHdrActive = 1u << 0u;
inline constexpr u32 kBudgetFlagArenaMode = 1u << 1u;
inline constexpr u32 kBudgetFlagPaperRoll = 1u << 2u;

// Scene flags shared with frame_context.slang.
inline constexpr u32 kSceneFlagOutdoor = 1u << 0u;
inline constexpr u32 kSceneFlagIndoor = 1u << 1u;
inline constexpr u32 kSceneFlagHasWater = 1u << 2u;
inline constexpr u32 kSceneFlagArena = 1u << 3u;
inline constexpr u32 kSceneFlagWorldMap = 1u << 4u;
inline constexpr u32 kSceneFlagHdrActive = 1u << 5u;
inline constexpr u32 kSceneFlagBoatScroll = 1u << 6u;
inline constexpr u32 kSceneFlagModernShadows = 1u << 7u;
inline constexpr u32 kSceneFlagModernLighting = 1u << 8u;
inline constexpr u32 kSceneFlagDetails = 1u << 9u;
inline constexpr u32 kSceneFlagFishingBypass = 1u << 10u;

// Combat aura flags shared with combat_aura_fx.slang (bit 1 retired).
inline constexpr u32 kAuraFlagMuted = 1u << 0u;
inline constexpr u32 kAuraFlagDepthValid = 1u << 2u;

inline constexpr usize kMaxCombatantAnchors = 6u;
inline constexpr usize kMaxShadowCascades = 4u;
inline constexpr usize kMaxUnifiedLocalLightsContract = 64u;
inline constexpr usize kMaxShadowedLocalLights = 8u;

// Shadow cascade flags shared with shadow_map_pbr.slang.
inline constexpr u32 kShadowFlagEnabled = 1u << 0u;
inline constexpr u32 kShadowFlagPoissonPcf = 1u << 1u;
inline constexpr u32 kShadowFlagCascadeBlend = 1u << 2u;
inline constexpr u32 kShadowFlagAlphaCutout = 1u << 3u;

struct alignas(16) ShaderVec4 {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
    f32 w = 0.0f;
};

struct alignas(16) ShaderInt4 {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    i32 w = 0;
};

// Matches LightingBudget in lighting_budget.slang (64 bytes std140).
struct alignas(16) LightingBudgetUbo {
    f32 hdr_headroom = 1.0f;
    f32 world_additive_limit = 0.12f;
    f32 battle_additive_limit = 0.10f;
    f32 paper_shoulder = 0.76f;

    f32 shadow_max_opacity = 0.74f;
    f32 multi_bounce_lift = 0.14f;
    f32 gi_ceiling = 0.08f;
    f32 spell_accent_cap = 0.16f;

    f32 actor_paper_white_gain = 0.015f;
    f32 actor_pigment_gain = 0.04f;
    f32 actor_ink_threshold_lo = 0.10f;
    f32 actor_ink_threshold_hi = 0.24f;

    f32 spec_cap = 0.12f;
    f32 bloom_threshold = 0.92f;
    f32 bloom_soft_knee = 0.25f;
    u32 budget_flags = kBudgetFlagPaperRoll;
};

// Matches FrameRenderContext in frame_context.slang (240 bytes std140).
struct alignas(16) FrameRenderContextUbo {
    ShaderVec4 camera_world_pos{};
    ShaderVec4 camera_delta{};
    ShaderVec4 boat_scroll_uv{};
    ShaderVec4 viewport_size{};

    f32 anim_time = 0.0f;
    u32 scene_flags = 0u;
    f32 max_shadow_reach = 141.0f;
    f32 solar_height = 0.5f;

    ShaderVec4 water_mask_range{};
    ShaderVec4 oklab_grade_shadow{};
    ShaderVec4 oklab_grade_mid{};
    ShaderVec4 oklab_grade_high{};
    ShaderVec4 sky_grade_params{};
    ShaderVec4 indoor_default_dir{};

    LightingBudgetUbo lighting_budget{};
};

// Matches StylizedShadingParams in stylized_shading.slang (128 bytes std140).
struct alignas(16) StylizedShadingUbo {
    ShaderVec4 cool_shadow_tint{};
    ShaderVec4 warm_key_tint{};
    ShaderVec4 velvet_cool_tint{};
    ShaderVec4 velvet_warm_tint{};
    ShaderVec4 mineral_stop_a{};
    ShaderVec4 mineral_stop_b{};
    ShaderVec4 mineral_stop_c{};
    ShaderVec4 shadow_glaze_and_ink{};
};

// Data-driven emitter rule entry uploaded per active scene/arena (48 bytes std140).
struct alignas(16) EmitterRuleEntry {
    ShaderInt4 match{}; // materialKey, paletteKey, regionSelector, surfaceFlags
    ShaderVec4 emit{};  // linear RGB emission, intensity gain
    ShaderVec4 extra{}; // edge feather U/V, additive knee, emitter radius
};

// Matches CombatantAnchor in combat_aura_fx.slang (48 bytes std140).
struct alignas(16) CombatantAnchorUbo {
    ShaderVec4 anchor_pos{};
    ShaderVec4 anchor_col{};
    ShaderVec4 foot_xy_view_z_team_sign{};
};

// Matches AuraStyle in combat_aura_fx.slang (48 bytes std140).
struct alignas(16) AuraStyleUbo {
    f32 beam_ground_gain = 0.056f;
    f32 presence_fill_gain = 0.032f;
    f32 presence_rim_gain = 0.083f;
    f32 focus_gain = 0.085f;

    f32 arena_rim_gain = 0.072f;
    f32 aura_halo_gain = 0.072f;
    f32 combined_aura_cap = 0.12f;
    f32 scene_fade = 1.0f;

    f32 effect_level = 1.0f;
    f32 anim_time = 0.0f;
    u32 aura_flags = 0u;
    f32 focal_pixels = 256.0f;
};

// Matches Smart Occlusion Reveal parameters across all 8 modes (16 bytes std140).
struct alignas(16) OcclusionRevealUbo {
    f32 mode = 1.0f;          // 0=Off..7=Contour (1=BacklitRim default)
    f32 wall_opacity = 0.90f; // foreground solid wall opacity (~90% for BacklitRim)
    f32 rim_intensity = 0.70f;
    f32 edge_softness = 0.50f;
};

// Matches ShadowCascadeParams in shadow_map_pbr.slang (112 bytes std140, RowMajor float4x4).
struct alignas(16) ShadowCascadeParamUbo {
    std::array<ShaderVec4, 4u> light_view_proj{}; // row-major 4x4 rows matching Slang SPIR-V RowMajor float4x4
    ShaderVec4 split_depths_and_texel{};          // x=splitNear, y=splitFar, z=texelWorldSize, w=blendMargin
    ShaderVec4 bias_and_pcf{};                    // x=normalOffsetBias, y=slopeDepthBias, z=constBias, w=pcfRadius
    ShaderVec4 atlas_rect{};                      // xy=atlasUvOffset, zw=atlasUvScale
};

// Matches CascadedShadowUniforms in shadow_map_pbr.slang (480 bytes std140).
struct alignas(16) ShadowCascadeHostUniforms {
    std::array<ShadowCascadeParamUbo, kMaxShadowCascades> cascades{};
    ShaderVec4 light_dir_and_count{}; // xyz=normalized dir toward directional light, w=active cascade count [0..4]
    ShaderVec4 shadow_params{};       // x=shadowStrength, y=invShadowMapRes, z=alphaCutout, w=bitcast<f32>(flags)
};

// Matches shadowed local-light arrays in light_composite.frag.slang / light_ao.frag.slang (256 bytes std140).
struct alignas(16) ShadowedLocalLightsUbo {
    std::array<ShaderVec4, kMaxShadowedLocalLights> local_pos_zr{}; // mask x/y, positive view Z, projected range
    std::array<ShaderVec4, kMaxShadowedLocalLights> linear_rgbi{};  // linear RGB and intensity (or params)
};

// Matches LightCompositeModUbo in light_composite.frag.slang (976 bytes std140, +96B aura_meta tail).
struct alignas(16) LightCompositeModUbo {
    ShaderVec4 mat_ground{};
    ShaderVec4 mat_actor{};
    ShaderVec4 mat_raised{};
    ShaderVec4 gain_rim_ao{};
    ShaderVec4 sun_dir_pad{};
    ShaderVec4 hdr_shadow_params{};
    ShaderVec4 depth_wet_params{};
    ShaderVec4 eye_candy_params{};
    ShaderVec4 eye_candy_time{};
    ShaderVec4 modern_params{};
    ShaderVec4 combat_focus_pos{};
    ShaderVec4 combat_impact_pos{};
    ShaderVec4 combat_impact_color{};
    ShaderVec4 direct_light_pos{};
    ShaderVec4 direct_light_color{};
    std::array<CombatantAnchorUbo, kMaxCombatantAnchors> combatants{};
    ShaderVec4 reserved_mode_params{};
    ShaderVec4 style_control_params{};
    ShaderVec4 view_params{};
    ShaderVec4 key_dir_radius{};
    ShaderVec4 local_ctrl{};
    std::array<ShaderVec4, kMaxShadowedLocalLights> local_pos_zr{};
    std::array<ShaderVec4, kMaxShadowedLocalLights> linear_rgbi{};
    OcclusionRevealUbo occlusion_reveal{};
    std::array<ShaderVec4, kMaxCombatantAnchors> aura_meta{};
};

[[nodiscard]] constexpr LightingBudgetUbo DefaultLightingBudget() noexcept {
    return LightingBudgetUbo{
        .hdr_headroom = 1.0f,
        .world_additive_limit = 0.12f,
        .battle_additive_limit = 0.10f,
        .paper_shoulder = 0.76f,
        .shadow_max_opacity = 0.74f,
        .multi_bounce_lift = 0.14f,
        .gi_ceiling = 0.08f,
        .spell_accent_cap = 0.16f,
        .actor_paper_white_gain = 0.015f,
        .actor_pigment_gain = 0.04f,
        .actor_ink_threshold_lo = 0.10f,
        .actor_ink_threshold_hi = 0.24f,
        .spec_cap = 0.12f,
        .bloom_threshold = 0.92f,
        .bloom_soft_knee = 0.25f,
        .budget_flags = kBudgetFlagPaperRoll,
    };
}

[[nodiscard]] constexpr FrameRenderContextUbo DefaultFrameRenderContext() noexcept {
    return FrameRenderContextUbo{
        .camera_world_pos = {0.0f, 0.0f, 0.0f, 0.0f},
        .camera_delta = {0.0f, 0.0f, 0.0f, 0.0f},
        .boat_scroll_uv = {0.0f, 0.0f, 0.0f, 0.0f},
        .viewport_size = {320.0f, 240.0f, 1.0f / 320.0f, 1.0f / 240.0f},
        .anim_time = 0.0f,
        .scene_flags = kSceneFlagOutdoor,
        .max_shadow_reach = 141.0f,
        .solar_height = 0.55f,
        .water_mask_range = {0.18f, 0.055f, 0.07f, 0.0f},
        .oklab_grade_shadow = {0.0f, 0.0f, 0.0f, 0.0f},
        .oklab_grade_mid = {0.0f, 0.0f, 0.0f, 0.0f},
        .oklab_grade_high = {0.0f, 0.0f, 0.0f, 0.0f},
        .sky_grade_params = {1.0f, 0.0f, 0.25f, 0.0f},
        .indoor_default_dir = {0.32f, 0.46f, 0.80f, 0.0f},
        .lighting_budget = DefaultLightingBudget(),
    };
}

static_assert(std::is_standard_layout_v<LightingBudgetUbo>);
static_assert(std::is_trivially_copyable_v<LightingBudgetUbo>);
static_assert(sizeof(LightingBudgetUbo) == 64u && sizeof(LightingBudgetUbo) % 16u == 0u);
static_assert(alignof(LightingBudgetUbo) == 16u);
static_assert(offsetof(LightingBudgetUbo, hdr_headroom) == 0u);
static_assert(offsetof(LightingBudgetUbo, world_additive_limit) == 4u);
static_assert(offsetof(LightingBudgetUbo, battle_additive_limit) == 8u);
static_assert(offsetof(LightingBudgetUbo, paper_shoulder) == 12u);
static_assert(offsetof(LightingBudgetUbo, shadow_max_opacity) == 16u);
static_assert(offsetof(LightingBudgetUbo, multi_bounce_lift) == 20u);
static_assert(offsetof(LightingBudgetUbo, gi_ceiling) == 24u);
static_assert(offsetof(LightingBudgetUbo, spell_accent_cap) == 28u);
static_assert(offsetof(LightingBudgetUbo, actor_paper_white_gain) == 32u);
static_assert(offsetof(LightingBudgetUbo, actor_pigment_gain) == 36u);
static_assert(offsetof(LightingBudgetUbo, actor_ink_threshold_lo) == 40u);
static_assert(offsetof(LightingBudgetUbo, actor_ink_threshold_hi) == 44u);
static_assert(offsetof(LightingBudgetUbo, spec_cap) == 48u);
static_assert(offsetof(LightingBudgetUbo, bloom_threshold) == 52u);
static_assert(offsetof(LightingBudgetUbo, bloom_soft_knee) == 56u);
static_assert(offsetof(LightingBudgetUbo, budget_flags) == 60u);

static_assert(std::is_standard_layout_v<FrameRenderContextUbo>);
static_assert(std::is_trivially_copyable_v<FrameRenderContextUbo>);
static_assert(sizeof(FrameRenderContextUbo) == 240u && sizeof(FrameRenderContextUbo) % 16u == 0u);
static_assert(alignof(FrameRenderContextUbo) == 16u);
static_assert(offsetof(FrameRenderContextUbo, camera_world_pos) == 0u);
static_assert(offsetof(FrameRenderContextUbo, camera_delta) == 16u);
static_assert(offsetof(FrameRenderContextUbo, boat_scroll_uv) == 32u);
static_assert(offsetof(FrameRenderContextUbo, viewport_size) == 48u);
static_assert(offsetof(FrameRenderContextUbo, anim_time) == 64u);
static_assert(offsetof(FrameRenderContextUbo, scene_flags) == 68u);
static_assert(offsetof(FrameRenderContextUbo, max_shadow_reach) == 72u);
static_assert(offsetof(FrameRenderContextUbo, solar_height) == 76u);
static_assert(offsetof(FrameRenderContextUbo, water_mask_range) == 80u);
static_assert(offsetof(FrameRenderContextUbo, oklab_grade_shadow) == 96u);
static_assert(offsetof(FrameRenderContextUbo, oklab_grade_mid) == 112u);
static_assert(offsetof(FrameRenderContextUbo, oklab_grade_high) == 128u);
static_assert(offsetof(FrameRenderContextUbo, sky_grade_params) == 144u);
static_assert(offsetof(FrameRenderContextUbo, indoor_default_dir) == 160u);
static_assert(offsetof(FrameRenderContextUbo, lighting_budget) == 176u);

static_assert(std::is_standard_layout_v<StylizedShadingUbo>);
static_assert(std::is_trivially_copyable_v<StylizedShadingUbo>);
static_assert(sizeof(StylizedShadingUbo) == 128u && sizeof(StylizedShadingUbo) % 16u == 0u);
static_assert(alignof(StylizedShadingUbo) == 16u);
static_assert(offsetof(StylizedShadingUbo, cool_shadow_tint) == 0u);
static_assert(offsetof(StylizedShadingUbo, warm_key_tint) == 16u);
static_assert(offsetof(StylizedShadingUbo, velvet_cool_tint) == 32u);
static_assert(offsetof(StylizedShadingUbo, velvet_warm_tint) == 48u);
static_assert(offsetof(StylizedShadingUbo, mineral_stop_a) == 64u);
static_assert(offsetof(StylizedShadingUbo, mineral_stop_b) == 80u);
static_assert(offsetof(StylizedShadingUbo, mineral_stop_c) == 96u);
static_assert(offsetof(StylizedShadingUbo, shadow_glaze_and_ink) == 112u);

static_assert(std::is_standard_layout_v<EmitterRuleEntry>);
static_assert(std::is_trivially_copyable_v<EmitterRuleEntry>);
static_assert(sizeof(EmitterRuleEntry) == 48u && sizeof(EmitterRuleEntry) % 16u == 0u);
static_assert(alignof(EmitterRuleEntry) == 16u);
static_assert(offsetof(EmitterRuleEntry, match) == 0u);
static_assert(offsetof(EmitterRuleEntry, emit) == 16u);
static_assert(offsetof(EmitterRuleEntry, extra) == 32u);

static_assert(std::is_standard_layout_v<CombatantAnchorUbo>);
static_assert(std::is_trivially_copyable_v<CombatantAnchorUbo>);
static_assert(sizeof(CombatantAnchorUbo) == 48u && sizeof(CombatantAnchorUbo) % 16u == 0u);
static_assert(alignof(CombatantAnchorUbo) == 16u);
static_assert(offsetof(CombatantAnchorUbo, anchor_pos) == 0u);
static_assert(offsetof(CombatantAnchorUbo, anchor_col) == 16u);
static_assert(offsetof(CombatantAnchorUbo, foot_xy_view_z_team_sign) == 32u);

static_assert(std::is_standard_layout_v<AuraStyleUbo>);
static_assert(std::is_trivially_copyable_v<AuraStyleUbo>);
static_assert(sizeof(AuraStyleUbo) == 48u && sizeof(AuraStyleUbo) % 16u == 0u);
static_assert(alignof(AuraStyleUbo) == 16u);
static_assert(offsetof(AuraStyleUbo, beam_ground_gain) == 0u);
static_assert(offsetof(AuraStyleUbo, presence_fill_gain) == 4u);
static_assert(offsetof(AuraStyleUbo, presence_rim_gain) == 8u);
static_assert(offsetof(AuraStyleUbo, focus_gain) == 12u);
static_assert(offsetof(AuraStyleUbo, arena_rim_gain) == 16u);
static_assert(offsetof(AuraStyleUbo, aura_halo_gain) == 20u);
static_assert(offsetof(AuraStyleUbo, combined_aura_cap) == 24u);
static_assert(offsetof(AuraStyleUbo, scene_fade) == 28u);
static_assert(offsetof(AuraStyleUbo, effect_level) == 32u);
static_assert(offsetof(AuraStyleUbo, anim_time) == 36u);
static_assert(offsetof(AuraStyleUbo, aura_flags) == 40u);
static_assert(offsetof(AuraStyleUbo, focal_pixels) == 44u);

static_assert(std::is_standard_layout_v<OcclusionRevealUbo>);
static_assert(std::is_trivially_copyable_v<OcclusionRevealUbo>);
static_assert(sizeof(OcclusionRevealUbo) == 16u && alignof(OcclusionRevealUbo) == 16u);

static_assert(std::is_standard_layout_v<ShadowCascadeParamUbo>);
static_assert(std::is_trivially_copyable_v<ShadowCascadeParamUbo>);
static_assert(sizeof(ShadowCascadeParamUbo) == 112u && sizeof(ShadowCascadeParamUbo) % 16u == 0u);
static_assert(alignof(ShadowCascadeParamUbo) == 16u);
static_assert(offsetof(ShadowCascadeParamUbo, light_view_proj) == 0u);
static_assert(offsetof(ShadowCascadeParamUbo, split_depths_and_texel) == 64u);
static_assert(offsetof(ShadowCascadeParamUbo, bias_and_pcf) == 80u);
static_assert(offsetof(ShadowCascadeParamUbo, atlas_rect) == 96u);

static_assert(std::is_standard_layout_v<ShadowCascadeHostUniforms>);
static_assert(std::is_trivially_copyable_v<ShadowCascadeHostUniforms>);
static_assert(sizeof(ShadowCascadeHostUniforms) == 480u && sizeof(ShadowCascadeHostUniforms) % 16u == 0u);
static_assert(alignof(ShadowCascadeHostUniforms) == 16u);
static_assert(offsetof(ShadowCascadeHostUniforms, cascades) == 0u);
static_assert(offsetof(ShadowCascadeHostUniforms, light_dir_and_count) == 448u);
static_assert(offsetof(ShadowCascadeHostUniforms, shadow_params) == 464u);

static_assert(std::is_standard_layout_v<ShadowedLocalLightsUbo>);
static_assert(std::is_trivially_copyable_v<ShadowedLocalLightsUbo>);
static_assert(sizeof(ShadowedLocalLightsUbo) == 256u && sizeof(ShadowedLocalLightsUbo) % 16u == 0u);
static_assert(alignof(ShadowedLocalLightsUbo) == 16u);
static_assert(offsetof(ShadowedLocalLightsUbo, local_pos_zr) == 0u);
static_assert(offsetof(ShadowedLocalLightsUbo, linear_rgbi) == 128u);

static_assert(std::is_standard_layout_v<LightCompositeModUbo>);
static_assert(std::is_trivially_copyable_v<LightCompositeModUbo>);
static_assert(sizeof(LightCompositeModUbo) == 976u && sizeof(LightCompositeModUbo) % 16u == 0u);
static_assert(alignof(LightCompositeModUbo) == 16u);
static_assert(offsetof(LightCompositeModUbo, combatants) == 240u);
static_assert(offsetof(LightCompositeModUbo, occlusion_reveal) == 864u);
static_assert(offsetof(LightCompositeModUbo, aura_meta) == 880u);

} // namespace client::gfx
