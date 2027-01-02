#pragma once

// Option D Hybrid 3D Shadow Projector (pure read-only Plane 4 adapter).
// Emits BOTH:
//   1. Cascaded/orthographic 3D shadow map frustums (texel-snapped light VP matrices,
//      receiver normal-offset + slope-scaled depth bias, soft PCF radius, billboarded
//      unified alpha-cutout shadow casters + 3D area occluders), AND
//   2. Analytic 3D capsule / contact AO sdk::ShadowCaster primitives for grounded feet
//      and low-GPU Fishing fallback,
// plus data-driven painted-oval suppression (strictly bypassed in --vanilla).

#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/view/scene_projector.hpp>
#include <bof3/view/view_policy.hpp>

#include <sdk/game_api.hpp>
#include <vector>

namespace bof3::view {

inline constexpr u32 kWildcardAreaId = 0xFFFFFFFFu;

struct ShadowCascadeFrustum {
    u32 cascade_index = 0u;
    u32 resolution = kDefaultShadowMapResolution;
    f32 split_near = 0.5f;
    f32 split_far = 16.0f;
    f32 blend_margin = 1.6f;
    f32 ortho_half_extent = 12.0f;
    f32 texel_world_size = 0.01f;
    f32 normal_offset_bias = kDefaultNormalOffsetBias;
    f32 slope_depth_bias = kDefaultSlopeDepthBias;
    f32 constant_depth_bias = kDefaultConstantDepthBias;
    f32 pcf_radius_texels = kDefaultShadowPcfRadius;
    sdk::Float3 snapped_light_origin{0.0f, 0.0f, 0.0f};
    Mat4F32 light_view{};
    Mat4F32 light_proj{};
    Mat4F32 light_view_proj{};
};

struct BillboardShadowCaster {
    u64 entity_id = 0u;
    sdk::Float3 world_position{0.0f, 0.0f, 0.0f};
    sdk::Float3 light_billboard_right{1.0f, 0.0f, 0.0f};
    sdk::Float3 light_billboard_up{0.0f, 1.0f, 0.0f};
    sdk::Float2 size{0.9f, 1.8f};
    sdk::Float2 uv_min{0.0f, 0.0f};
    sdk::Float2 uv_max{1.0f, 1.0f};
    u64 texture_id = 0u;
    f32 alpha_cutout_threshold = 0.5f;
    bool from_sprite_composition = false;
    u32 composition_layer_index = 0u;
};

struct AreaShadowOccluder {
    usize area_mesh_index = 0u;
    u64 draw_id = 0u;
    sdk::Float3 aabb_min{0.0f, 0.0f, 0.0f};
    sdk::Float3 aabb_max{0.0f, 0.0f, 0.0f};
    u8 render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
};

struct PaintedOvalSuppressionRule {
    u32 area_id = kWildcardAreaId;
    u64 sprite_key_hash = 0u; // 0 = wildcard
    bool suppress_party = true;
    bool suppress_npcs = true;
    bool suppress_enemies = true;
};

struct ProjectedShadowFrame {
    void ClearForReuse() noexcept;

    u32 area_id = 0u;
    u32 shadow_map_resolution = 0u;
    sdk::Float3 light_dir_to_sun{0.35f, 0.85f, 0.39f};
    bool using_fishing_capsule_fallback = false;
    bool suppress_painted_ovals = false;
    bool vanilla_bypass = false;

    std::vector<ShadowCascadeFrustum> cascades{};
    std::vector<BillboardShadowCaster> billboard_casters{};
    std::vector<AreaShadowOccluder> area_occluders{};
    std::vector<sdk::ShadowCaster> capsule_casters{};
    std::vector<u64> suppressed_oval_entity_ids{};
};

class ShadowProjector {
public:
    ShadowProjector();

    void ClearOvalSuppressionRules() noexcept { m_oval_rules.clear(); }
    void AddOvalSuppressionRule(PaintedOvalSuppressionRule rule) { m_oval_rules.push_back(rule); }
    [[nodiscard]] Span<const PaintedOvalSuppressionRule> OvalSuppressionRules() const noexcept { return m_oval_rules; }

    [[nodiscard]] bool ShouldSuppressPaintedOval(u32 area_id, u64 sprite_key_hash, VisualActorRole role,
                                                 const EnhancementPolicy& policy) const noexcept;

    void ProjectInto(const ProjectedSceneFrame& scene, sim_world::GamePhase phase, const EnhancementPolicy& policy,
                     ProjectedShadowFrame& out) const;
    [[nodiscard]] ProjectedShadowFrame Project(const ProjectedSceneFrame& scene, sim_world::GamePhase phase,
                                               const EnhancementPolicy& policy) const;

    [[nodiscard]] static bool SubmitToRender(const sdk::HostServiceTable& services,
                                             const ProjectedShadowFrame& frame) noexcept;

private:
    std::vector<PaintedOvalSuppressionRule> m_oval_rules{};
};

} // namespace bof3::view
