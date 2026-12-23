#pragma once

// Grounded contact/blob and directional billboard shadow descriptor math.
// Pure noexcept value computations with zero heap allocations.

#include <engine/base/math.hpp>

#include <array>

namespace client {

using core::f32;
using core::u8;
using core::Vec3;

inline constexpr f32 kDefaultShadowBaseOpacity = 0.55f;
inline constexpr f32 kDefaultShadowHeightFadeDist = 3.0f;
inline constexpr f32 kDefaultContactRadiusScaleX = 0.42f;
inline constexpr f32 kDefaultContactRadiusScaleZ = 0.28f;
inline constexpr f32 kDefaultGroundBiasY = 0.005f;
inline constexpr f32 kDefaultMaxShadowCastDistance = 4.0f;
inline constexpr f32 kDefaultMinLightElevationSin = 0.20f;
inline constexpr f32 kDefaultDirectionalOpacityScale = 0.65f;
inline constexpr Vec3 kDefaultLightDirection{0.35f, 0.85f, 0.40f};
inline constexpr core::usize kShadowQuadCornerCount = 4u;

enum class SpriteShadowKind : u8 {
    None = 0,
    ContactBlob,
    DirectionalBillboard,
    Combined,
};

struct SpriteShadowCasterDesc {
    Vec3 foot_world_pos{0.0f, 0.0f, 0.0f};
    f32 ground_y = 0.0f;
    f32 sprite_width = 1.0f;
    f32 sprite_height = 1.0f;
    f32 base_opacity = kDefaultShadowBaseOpacity;
    f32 height_fade_distance = kDefaultShadowHeightFadeDist;
};

struct SpriteShadowLightDesc {
    Vec3 dir_to_light = kDefaultLightDirection;
    f32 max_cast_distance = kDefaultMaxShadowCastDistance;
    f32 min_elevation_sin = kDefaultMinLightElevationSin;
    f32 directional_opacity_scale = kDefaultDirectionalOpacityScale;
};

struct ContactBlobShadowDesc {
    Vec3 center{0.0f, 0.0f, 0.0f};
    f32 radius_x = 0.0f;
    f32 radius_z = 0.0f;
    f32 opacity = 0.0f;
    bool visible = false;
};

struct DirectionalShadowQuadDesc {
    // Corners ordered: foot-left, foot-right, tip-right, tip-left on the ground plane.
    std::array<Vec3, kShadowQuadCornerCount> corners{};
    f32 shear_x = 0.0f;
    f32 shear_z = 0.0f;
    f32 cast_length = 0.0f;
    f32 opacity = 0.0f;
    bool visible = false;
};

struct SpriteShadowResult {
    ContactBlobShadowDesc contact{};
    DirectionalShadowQuadDesc directional{};
};

[[nodiscard]] ContactBlobShadowDesc ComputeContactBlobShadow(const SpriteShadowCasterDesc& caster) noexcept;
[[nodiscard]] DirectionalShadowQuadDesc ComputeDirectionalBillboardShadow(const SpriteShadowCasterDesc& caster,
                                                                          const SpriteShadowLightDesc& light) noexcept;
[[nodiscard]] SpriteShadowResult ComputeSpriteShadows(SpriteShadowKind kind, const SpriteShadowCasterDesc& caster,
                                                      const SpriteShadowLightDesc& light) noexcept;

} // namespace client
