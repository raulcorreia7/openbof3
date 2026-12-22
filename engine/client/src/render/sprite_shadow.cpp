#include <engine/client/sprite_shadow.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr f32 kMinVisibilityOpacity = 1e-4f;
constexpr f32 kMinDirLen = 1e-5f;
constexpr f32 kMinRadiusScale = 0.35f;
constexpr f32 kMaxRadiusGrowPerUnit = 0.12f;
constexpr f32 kHalf = 0.5f;
constexpr f32 kUnit = 1.0f;

[[nodiscard]] f32 ComputeHeightAttenuation(f32 height_above_ground, f32 fade_distance) noexcept {
    if (!std::isfinite(height_above_ground) || !std::isfinite(fade_distance) || fade_distance <= 0.0f) {
        return 0.0f;
    }
    const f32 clamped_h = std::max(0.0f, height_above_ground);
    return std::clamp(kUnit - (clamped_h / fade_distance), 0.0f, kUnit);
}

[[nodiscard]] Vec3 SafeNormalizeLight(const Vec3& dir) noexcept {
    const f32 len_sq = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
    if (!std::isfinite(len_sq) || len_sq <= kMinDirLen * kMinDirLen) {
        return {0.0f, kUnit, 0.0f};
    }
    const f32 inv_len = kUnit / std::sqrt(len_sq);
    return {dir.x * inv_len, dir.y * inv_len, dir.z * inv_len};
}

} // namespace

ContactBlobShadowDesc ComputeContactBlobShadow(const SpriteShadowCasterDesc& caster) noexcept {
    ContactBlobShadowDesc out{};
    if (caster.sprite_width <= 0.0f || caster.sprite_height <= 0.0f || caster.base_opacity <= 0.0f) {
        return out;
    }
    if (!std::isfinite(caster.foot_world_pos.x) || !std::isfinite(caster.foot_world_pos.y) ||
        !std::isfinite(caster.foot_world_pos.z) || !std::isfinite(caster.ground_y)) {
        return out;
    }
    const f32 height_above = std::max(0.0f, caster.foot_world_pos.y - caster.ground_y);
    const f32 attenuation = ComputeHeightAttenuation(height_above, caster.height_fade_distance);
    const f32 opacity = std::clamp(caster.base_opacity, 0.0f, kUnit) * attenuation;
    if (opacity <= kMinVisibilityOpacity) return out;

    const f32 radius_scale = std::max(kMinRadiusScale, kUnit - (height_above * kMaxRadiusGrowPerUnit));
    out.center = {caster.foot_world_pos.x, caster.ground_y + kDefaultGroundBiasY, caster.foot_world_pos.z};
    out.radius_x = caster.sprite_width * kDefaultContactRadiusScaleX * radius_scale;
    out.radius_z = caster.sprite_width * kDefaultContactRadiusScaleZ * radius_scale;
    out.opacity = opacity;
    out.visible = true;
    return out;
}

DirectionalShadowQuadDesc ComputeDirectionalBillboardShadow(const SpriteShadowCasterDesc& caster,
                                                            const SpriteShadowLightDesc& light) noexcept {
    DirectionalShadowQuadDesc out{};
    if (caster.sprite_width <= 0.0f || caster.sprite_height <= 0.0f || caster.base_opacity <= 0.0f) {
        return out;
    }
    const Vec3 to_light = SafeNormalizeLight(light.dir_to_light);
    const f32 min_sin =
        std::clamp(std::isfinite(light.min_elevation_sin) ? light.min_elevation_sin : kDefaultMinLightElevationSin,
                   kMinDirLen, kUnit);
    if (to_light.y <= 0.0f) return out;

    const f32 height_above = std::max(0.0f, caster.foot_world_pos.y - caster.ground_y);
    const f32 attenuation = ComputeHeightAttenuation(height_above, caster.height_fade_distance);
    const f32 opacity = std::clamp(caster.base_opacity, 0.0f, kUnit) *
                        std::clamp(light.directional_opacity_scale, 0.0f, kUnit) * attenuation;
    if (opacity <= kMinVisibilityOpacity) return out;

    const f32 clamped_y = std::max(to_light.y, min_sin);
    const f32 raw_shear_x = -to_light.x / clamped_y;
    const f32 raw_shear_z = -to_light.z / clamped_y;
    const f32 raw_len = std::sqrt(raw_shear_x * raw_shear_x + raw_shear_z * raw_shear_z) * caster.sprite_height;
    const f32 max_dist = std::max(0.0f, std::isfinite(light.max_cast_distance) ? light.max_cast_distance
                                                                               : kDefaultMaxShadowCastDistance);
    const f32 clamp_scale = (raw_len > max_dist && raw_len > kMinDirLen) ? (max_dist / raw_len) : kUnit;

    const f32 dx = raw_shear_x * caster.sprite_height * clamp_scale;
    const f32 dz = raw_shear_z * caster.sprite_height * clamp_scale;
    const f32 half_w = caster.sprite_width * kHalf;
    const f32 shadow_y = caster.ground_y + kDefaultGroundBiasY;
    const f32 base_x = caster.foot_world_pos.x;
    const f32 base_z = caster.foot_world_pos.z;

    out.corners = {{
        {base_x - half_w, shadow_y, base_z},
        {base_x + half_w, shadow_y, base_z},
        {base_x + half_w + dx, shadow_y, base_z + dz},
        {base_x - half_w + dx, shadow_y, base_z + dz},
    }};
    out.shear_x = raw_shear_x * clamp_scale;
    out.shear_z = raw_shear_z * clamp_scale;
    out.cast_length = std::sqrt(dx * dx + dz * dz);
    out.opacity = opacity;
    out.visible = true;
    return out;
}

SpriteShadowResult ComputeSpriteShadows(SpriteShadowKind kind, const SpriteShadowCasterDesc& caster,
                                        const SpriteShadowLightDesc& light) noexcept {
    SpriteShadowResult result{};
    switch (kind) {
    case SpriteShadowKind::None:
        break;
    case SpriteShadowKind::ContactBlob:
        result.contact = ComputeContactBlobShadow(caster);
        break;
    case SpriteShadowKind::DirectionalBillboard:
        result.directional = ComputeDirectionalBillboardShadow(caster, light);
        break;
    case SpriteShadowKind::Combined:
        result.contact = ComputeContactBlobShadow(caster);
        result.directional = ComputeDirectionalBillboardShadow(caster, light);
        break;
    }
    return result;
}

} // namespace client
