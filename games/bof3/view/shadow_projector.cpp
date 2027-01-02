#include <bof3/view/shadow_projector.hpp>
#include <engine/core/math.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bof3::view {

namespace {

constexpr f32 kMinDirectionLengthSq = 1e-10f;
constexpr u32 kMinCascadeResolution = 64u;
constexpr f32 kMaxPcfRadiusTexels = 4.0f;
constexpr f32 kCapsuleRadiusScale = 1.05f;
constexpr f32 kMinCapsuleRadius = 0.20f;
constexpr f32 kMinCapsuleHeight = 0.35f;
inline constexpr f32 kPracticalSplitLambda = 0.65f;
inline constexpr f32 kCascadeBlendFraction = 0.12f;
inline constexpr f32 kShadowMaxDistance = 48.0f;
inline constexpr f32 kLightBackoffPadding = 32.0f;

[[nodiscard]] Vec3 SafeNormalize3(Vec3 v, Vec3 fallback) noexcept {
    const f32 len2 = ::core::math::LengthSq(v);
    if (len2 <= kMinDirectionLengthSq) return fallback;
    return v * (1.0f / std::sqrt(len2));
}

[[nodiscard]] Mat4F32 PackMat4(const Mat4& mat) noexcept {
    Mat4F32 out{};
    static_assert(sizeof(Mat4) == sizeof(out.m));
    std::memcpy(out.m.data(), &mat[0][0], sizeof(out.m));
    return out;
}

[[nodiscard]] f32 ComputePracticalSplit(f32 near_z, f32 far_z, u32 index, u32 count) noexcept {
    const f32 ratio = static_cast<f32>(index) / static_cast<f32>(count);
    const f32 log_split = near_z * std::pow(far_z / near_z, ratio);
    const f32 uni_split = near_z + (far_z - near_z) * ratio;
    return kPracticalSplitLambda * log_split + (1.0f - kPracticalSplitLambda) * uni_split;
}

[[nodiscard]] ShadowCascadeFrustum BuildTexelSnappedCascade(u32 cascade_index, u32 cascade_count, u32 resolution,
                                                            f32 split_near, f32 split_far, Vec3 focus_world,
                                                            Vec3 light_dir_to_sun,
                                                            const EnhancementPolicy& policy) noexcept {
    ShadowCascadeFrustum c{};
    c.cascade_index = cascade_index;
    c.resolution = resolution;
    c.split_near = split_near;
    c.split_far = split_far;
    c.blend_margin = (cascade_index + 1u < cascade_count) ? (split_far - split_near) * kCascadeBlendFraction : 0.0f;

    const f32 half_extent = std::max((split_far - split_near) * 0.65f + 4.0f, 4.0f);
    c.ortho_half_extent = half_extent;
    c.texel_world_size = (2.0f * half_extent) / static_cast<f32>(std::max(resolution, kMinCascadeResolution));

    const Vec3 up_hint = std::fabs(light_dir_to_sun.y) > 0.98f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    const Vec3 right = SafeNormalize3(::core::math::Cross(up_hint, light_dir_to_sun), Vec3{1.0f, 0.0f, 0.0f});
    const Vec3 up = ::core::math::Cross(light_dir_to_sun, right);

    // Snap cascade center in light space to exact shadow-map texel increments (zero edge shimmer).
    const f32 lx = ::core::math::Dot(focus_world, right);
    const f32 ly = ::core::math::Dot(focus_world, up);
    const f32 lz = ::core::math::Dot(focus_world, light_dir_to_sun);
    const f32 snapped_lx = std::floor(lx / c.texel_world_size + 0.5f) * c.texel_world_size;
    const f32 snapped_ly = std::floor(ly / c.texel_world_size + 0.5f) * c.texel_world_size;
    c.snapped_light_origin = {snapped_lx, snapped_ly, lz};

    const Vec3 snapped_world = right * snapped_lx + up * snapped_ly + light_dir_to_sun * lz;
    const f32 backoff = half_extent + kLightBackoffPadding;
    const Vec3 light_eye = snapped_world + light_dir_to_sun * backoff;

    const Mat4 view = ::core::math::LookAt(light_eye, snapped_world, up);
    const Mat4 proj = ::core::math::OrthoZo(-half_extent, half_extent, -half_extent, half_extent, 0.5f, backoff * 2.0f);
    c.light_view = PackMat4(view);
    c.light_proj = PackMat4(proj);
    c.light_view_proj = PackMat4(::core::math::Mul(proj, view));

    const f32 cascade_scale = 1.0f + 0.35f * static_cast<f32>(cascade_index);
    c.normal_offset_bias = std::max(policy.shadow_normal_offset_bias, 0.0f) * cascade_scale;
    c.slope_depth_bias = std::max(policy.shadow_slope_depth_bias, 0.0f) * cascade_scale;
    c.constant_depth_bias = kDefaultConstantDepthBias * cascade_scale;
    c.pcf_radius_texels = std::clamp(policy.shadow_pcf_radius, 0.5f, kMaxPcfRadiusTexels);
    return c;
}

void EmitCascadesAndCasters(const ProjectedSceneFrame& scene, Vec3 light_dir, const EnhancementPolicy& policy,
                            ProjectedShadowFrame& out) {
    const u32 count = std::clamp(policy.shadow_cascade_count, 1u, kMaxShadowCascadeCount);
    const u32 res = std::max(policy.shadow_map_resolution, 256u);
    out.shadow_map_resolution = res;
    const f32 near_z = std::max(scene.camera.near_plane, 0.25f);
    const f32 far_z = std::min(scene.camera.far_plane, kShadowMaxDistance);
    const Vec3 focus{scene.camera.target.x, scene.camera.target.y, scene.camera.target.z};

    f32 prev_split = near_z;
    for (u32 i = 0u; i < count; ++i) {
        const f32 next_split = ComputePracticalSplit(near_z, far_z, i + 1u, count);
        out.cascades.push_back(
            BuildTexelSnappedCascade(i, count, res, prev_split, next_split, focus, light_dir, policy));
        prev_split = next_split;
    }

    for (usize i = 0u; i < scene.area_meshes.size(); ++i) {
        const auto& am = scene.area_meshes[i];
        if (!am.is_occluder && !am.casts_shadow) continue;
        out.area_occluders.push_back(AreaShadowOccluder{
            .area_mesh_index = i,
            .draw_id = am.draw_id,
            .aabb_min = am.aabb_min,
            .aabb_max = am.aabb_max,
            .render_class = am.material.render_class,
        });
    }

    const Vec3 bb_right =
        SafeNormalize3(::core::math::Cross(Vec3{0.0f, 1.0f, 0.0f}, light_dir), Vec3{1.0f, 0.0f, 0.0f});
    for (const auto& actor : scene.billboard_actors) {
        if (!actor.inherit_shadow || actor.sprite_count == 0u) continue;
        const usize end_idx = std::min(actor.first_sprite_index + actor.sprite_count, scene.sprites.size());
        for (usize s_idx = actor.first_sprite_index; s_idx < end_idx; ++s_idx) {
            const auto& spr = scene.sprites[s_idx];
            out.billboard_casters.push_back(BillboardShadowCaster{
                .entity_id = actor.entity_id,
                .world_position = spr.position,
                .light_billboard_right = {bb_right.x, bb_right.y, bb_right.z},
                .light_billboard_up = {0.0f, 1.0f, 0.0f},
                .size = spr.size,
                .uv_min = spr.uv_min,
                .uv_max = spr.uv_max,
                .texture_id = spr.texture_id,
                .alpha_cutout_threshold = actor.alpha_cutout_threshold,
                .from_sprite_composition = (actor.composition_layer_count > 0u),
                .composition_layer_index = static_cast<u32>(s_idx - actor.first_sprite_index),
            });
        }
    }
}

void EmitCapsuleShadowCasters(const ProjectedSceneFrame& scene, ProjectedShadowFrame& out) {
    for (const auto& actor : scene.billboard_actors) {
        const f32 height_above_ground = std::max(0.0f, actor.position.y - actor.ground_y);
        const bool is_grounded = actor.grounded && height_above_ground <= kGroundContactTolerance;
        const f32 alpha = std::clamp(0.72f * std::exp(-height_above_ground * 0.85f), 0.08f, 0.78f);

        sdk::ShadowCaster caster{};
        caster.entity_id = actor.entity_id;
        caster.x = actor.position.x;
        caster.y = actor.ground_y;
        caster.z = actor.position.z;
        caster.radius = std::max(actor.half_width * kCapsuleRadiusScale, kMinCapsuleRadius);
        caster.height = std::max(actor.half_height * 2.0f, kMinCapsuleHeight);
        caster.alpha = alpha;
        caster.flags = sdk::kShadowCasterFlagWorldSpace;
        if (is_grounded) caster.flags |= sdk::kShadowCasterFlagGrounded;
        out.capsule_casters.push_back(caster);
    }
}

[[nodiscard]] bool RuleMatchesRole(const PaintedOvalSuppressionRule& rule, VisualActorRole role) noexcept {
    if (role == VisualActorRole::PartyMember) return rule.suppress_party;
    if (role == VisualActorRole::BattleEnemy || role == VisualActorRole::BattleBoss) return rule.suppress_enemies;
    return rule.suppress_npcs;
}

} // namespace

ShadowProjector::ShadowProjector() {
    m_oval_rules.push_back(PaintedOvalSuppressionRule{});
}

bool ShadowProjector::ShouldSuppressPaintedOval(u32 area_id, u64 sprite_key_hash, VisualActorRole role,
                                                const EnhancementPolicy& policy) const noexcept {
    if (policy.IsVanilla() || !policy.suppress_painted_ovals) return false;
    return std::ranges::any_of(m_oval_rules, [&](const auto& rule) {
        const bool area_ok = (rule.area_id == kWildcardAreaId || rule.area_id == area_id);
        const bool sprite_ok = (rule.sprite_key_hash == 0u || rule.sprite_key_hash == sprite_key_hash);
        return area_ok && sprite_ok && RuleMatchesRole(rule, role);
    });
}

void ProjectedShadowFrame::ClearForReuse() noexcept {
    auto keep_cascades = std::move(cascades);
    auto keep_billboards = std::move(billboard_casters);
    auto keep_occluders = std::move(area_occluders);
    auto keep_capsules = std::move(capsule_casters);
    auto keep_ovals = std::move(suppressed_oval_entity_ids);
    keep_cascades.clear();
    keep_billboards.clear();
    keep_occluders.clear();
    keep_capsules.clear();
    keep_ovals.clear();
    *this = ProjectedShadowFrame{};
    cascades = std::move(keep_cascades);
    billboard_casters = std::move(keep_billboards);
    area_occluders = std::move(keep_occluders);
    capsule_casters = std::move(keep_capsules);
    suppressed_oval_entity_ids = std::move(keep_ovals);
}

void ShadowProjector::ProjectInto(const ProjectedSceneFrame& scene, sim_world::GamePhase phase,
                                  const EnhancementPolicy& policy, ProjectedShadowFrame& out) const {
    out.ClearForReuse();
    out.area_id = scene.area_id;
    out.vanilla_bypass = policy.IsVanilla();
    const Vec3 light_dir = SafeNormalize3(
        Vec3{scene.environment.sun_direction.x, scene.environment.sun_direction.y, scene.environment.sun_direction.z},
        Vec3{0.35f, 0.85f, 0.39f});
    out.light_dir_to_sun = {light_dir.x, light_dir.y, light_dir.z};

    if (policy.IsVanilla()) {
        out.suppress_painted_ovals = false;
        return;
    }

    const bool fishing_fallback = (phase == sim_world::GamePhase::Fishing) || policy.low_gpu_fishing_fallback;
    out.using_fishing_capsule_fallback = fishing_fallback;

    if (policy.cascaded_shadows && !fishing_fallback) {
        EmitCascadesAndCasters(scene, light_dir, policy, out);
    }
    if (policy.contact_ao_capsules || fishing_fallback) {
        EmitCapsuleShadowCasters(scene, out);
    }

    const bool modern_shadow_active = !out.cascades.empty() || !out.capsule_casters.empty();
    out.suppress_painted_ovals = modern_shadow_active && policy.suppress_painted_ovals;
    if (out.suppress_painted_ovals) {
        for (const auto& actor : scene.billboard_actors) {
            if (ShouldSuppressPaintedOval(scene.area_id, actor.sprite_key_hash, actor.role, policy)) {
                out.suppressed_oval_entity_ids.push_back(actor.entity_id);
            }
        }
    }
}

ProjectedShadowFrame ShadowProjector::Project(const ProjectedSceneFrame& scene, sim_world::GamePhase phase,
                                              const EnhancementPolicy& policy) const {
    ProjectedShadowFrame out{};
    ProjectInto(scene, phase, policy, out);
    return out;
}

bool ShadowProjector::SubmitToRender(const sdk::HostServiceTable& services,
                                     const ProjectedShadowFrame& frame) noexcept {
    if (!sdk::SupportsShadowCasters(&services)) return false;
    return sdk::SubmitShadowCasters(&services, frame.capsule_casters);
}

} // namespace bof3::view
