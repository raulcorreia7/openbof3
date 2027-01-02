#include "renderer_scene_state.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client::internal {

namespace {

constexpr Vec2 kWhite{0.5f, 0.5f};
constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr u32 kContactSegments = 16u;
constexpr f32 kContactCoreRadiusRatio = 0.58f;
constexpr f32 kContactOuterFeatherScale = 1.18f;
constexpr u32 kCastLengthSegments = 4u;
constexpr f32 kCastBaseWidthRatio = 0.72f;
constexpr f32 kCastWidthTaper = 0.45f;
constexpr f32 kCastBulgeFactor = 0.12f;
constexpr f32 kCastCoreWidthRatio = 0.52f;
constexpr f32 kCastAlphaQuadFalloff = 0.35f;
constexpr f32 kMinShadowOpacity = 0.01f;
constexpr f32 kAltitudeContactDecay = 2.2f;
constexpr f32 kAltitudeCastOpacityFalloff = 0.40f;
constexpr f32 kAltitudeCastWidthExpand = 0.14f;
constexpr f32 kMaxAltitudeExpand = 4.0f;
constexpr f32 kAltitudeDetachPxPerUnit = 6.0f;
constexpr f32 kMaxAltitudeDetachRatio = 0.85f;
constexpr f32 kAltitudeHeightNormRefPx = 48.0f;
constexpr f32 kAltitudeHeightNormMin = 0.35f;
constexpr f32 kAltitudeHeightNormMax = 2.0f;

void PushShadowQuad(Scene& scene, Vec2 p0, Vec4 c0, Vec2 p1, Vec4 c1, Vec2 p2, Vec4 c2, Vec2 p3, Vec4 c3, f32 inv_w,
                    f32 inv_h, f32 depth) {
    scene.quad_vertices.push_back({Vec3{p0.x * inv_w, p0.y * inv_h, depth}, kWhite, c0});
    scene.quad_vertices.push_back({Vec3{p1.x * inv_w, p1.y * inv_h, depth}, kWhite, c1});
    scene.quad_vertices.push_back({Vec3{p2.x * inv_w, p2.y * inv_h, depth}, kWhite, c2});
    scene.quad_vertices.push_back({Vec3{p3.x * inv_w, p3.y * inv_h, depth}, kWhite, c3});
    scene.batches.back().count += core::kQuadVertexCount;
}

void EmitFeatheredContactEllipse(Scene& scene, Vec2 center_px, f32 rx_px, f32 ry_px, Vec4 core_color, UVec2 viewport,
                                 f32 depth) {
    const f32 inv_w = 1.0f / static_cast<f32>(std::max(1u, viewport.x));
    const f32 inv_h = 1.0f / static_cast<f32>(std::max(1u, viewport.y));
    const Vec4 edge_color{core_color.x, core_color.y, core_color.z, 0.0f};
    const f32 core_rx = rx_px * kContactCoreRadiusRatio;
    const f32 core_ry = ry_px * kContactCoreRadiusRatio;
    const f32 outer_rx = rx_px * kContactOuterFeatherScale;
    const f32 outer_ry = ry_px * kContactOuterFeatherScale;
    scene.BeginQuads(1, {}, sim::BlendMode::Alpha);
    for (u32 i = 0u; i < kContactSegments; ++i) {
        const f32 a0 = (kTwoPi * static_cast<f32>(i)) / static_cast<f32>(kContactSegments);
        const f32 a1 = (kTwoPi * static_cast<f32>(i + 1u)) / static_cast<f32>(kContactSegments);
        const f32 c0 = std::cos(a0);
        const f32 s0 = std::sin(a0);
        const f32 c1 = std::cos(a1);
        const f32 s1 = std::sin(a1);
        const Vec2 in0{center_px.x + c0 * core_rx, center_px.y + s0 * core_ry};
        const Vec2 in1{center_px.x + c1 * core_rx, center_px.y + s1 * core_ry};
        const Vec2 out0{center_px.x + c0 * outer_rx, center_px.y + s0 * outer_ry};
        const Vec2 out1{center_px.x + c1 * outer_rx, center_px.y + s1 * outer_ry};
        // Inner core wedge (center -> core ring) + outer smooth feather ring (core -> 0 alpha).
        PushShadowQuad(scene, center_px, core_color, center_px, core_color, in1, core_color, in0, core_color, inv_w,
                       inv_h, depth);
        PushShadowQuad(scene, in0, core_color, in1, core_color, out1, edge_color, out0, edge_color, inv_w, inv_h,
                       depth);
    }
}

[[nodiscard]] f32 CastSliceHalfWidth(f32 radius_px, f32 t) noexcept {
    return radius_px * (kCastBaseWidthRatio * (1.0f - kCastWidthTaper * t) + kCastBulgeFactor * std::sin(t * kPi));
}

[[nodiscard]] f32 CastSliceAlpha(f32 base_alpha, f32 t) noexcept {
    const f32 rem = std::clamp(1.0f - t, 0.0f, 1.0f);
    return base_alpha * rem * (1.0f - kCastAlphaQuadFalloff * t);
}

} // namespace

void EmitDirectedShadowQuad(Scene& scene, Vec2 foot_px, f32 radius_px, Vec2 dir_2d, f32 length_px, Vec4 color,
                            UVec2 viewport, f32 depth) {
    const f32 inv_w = 1.0f / static_cast<f32>(std::max(1u, viewport.x));
    const f32 inv_h = 1.0f / static_cast<f32>(std::max(1u, viewport.y));
    const Vec2 perp{-dir_2d.y, dir_2d.x};
    const Vec4 zero_a{color.x, color.y, color.z, 0.0f};
    scene.BeginQuads(1, {}, sim::BlendMode::Alpha);

    for (u32 seg = 0u; seg < kCastLengthSegments; ++seg) {
        const f32 t0 = static_cast<f32>(seg) / static_cast<f32>(kCastLengthSegments);
        const f32 t1 = static_cast<f32>(seg + 1u) / static_cast<f32>(kCastLengthSegments);
        const Vec2 c0 = foot_px + dir_2d * (length_px * t0);
        const Vec2 c1 = foot_px + dir_2d * (length_px * t1);
        const f32 w0 = CastSliceHalfWidth(radius_px, t0);
        const f32 w1 = CastSliceHalfWidth(radius_px, t1);
        const f32 cw0 = w0 * kCastCoreWidthRatio;
        const f32 cw1 = w1 * kCastCoreWidthRatio;
        const Vec4 col0{color.x, color.y, color.z, CastSliceAlpha(color.w, t0)};
        const Vec4 col1{color.x, color.y, color.z, CastSliceAlpha(color.w, t1)};

        const Vec2 ol0 = c0 - perp * w0;
        const Vec2 cl0 = c0 - perp * cw0;
        const Vec2 cr0 = c0 + perp * cw0;
        const Vec2 or0 = c0 + perp * w0;
        const Vec2 ol1 = c1 - perp * w1;
        const Vec2 cl1 = c1 - perp * cw1;
        const Vec2 cr1 = c1 + perp * cw1;
        const Vec2 or1 = c1 + perp * w1;

        // Left feather strip, central core strip, right feather strip (all outer edges & tip fade to 0 alpha).
        PushShadowQuad(scene, ol0, zero_a, cl0, col0, cl1, col1, ol1, zero_a, inv_w, inv_h, depth);
        PushShadowQuad(scene, cl0, col0, cr0, col0, cr1, col1, cl1, col1, inv_w, inv_h, depth);
        PushShadowQuad(scene, cr0, col0, or0, zero_a, or1, zero_a, cr1, col1, inv_w, inv_h, depth);
    }
}

void EmitCharacterShadowQuads(Scene& scene, const CharacterShadowQuadParams& params,
                              const WorldLightingState& lighting) {
    CharacterShadowProjection proj =
        SolveCharacterShadow(params.foot_px, params.radius_px, params.height_px, lighting, params.depth);
    if (params.entity_id != 0u && params.dt_sec > 0.0f) {
        proj = scene.shadow_smoother.Smooth(params.entity_id, params.foot_px, proj, params.dt_sec,
                                            kDefaultShadowSmoothTauSec, kDefaultShadowCutDistancePx, params.viewport);
    }
    const f32 altitude = std::max(0.0f, params.altitude);
    const f32 contact_alt_atten = altitude > 0.0f ? std::exp(-altitude * kAltitudeContactDecay) : 1.0f;
    const f32 contact_alpha = proj.contact_opacity * params.opacity_scale * contact_alt_atten;
    if (params.grounded && contact_alpha > kMinShadowOpacity) {
        EmitFeatheredContactEllipse(scene, params.foot_px, params.radius_px, params.radius_px * params.contact_y_aspect,
                                    Vec4{proj.shadow_tint, contact_alpha}, params.viewport, params.depth);
    }

    const f32 base_cast_radius = params.cast_radius_px > 0.0f ? params.cast_radius_px : params.radius_px;
    const f32 cast_alt_atten = altitude > 0.0f ? (1.0f / (1.0f + altitude * kAltitudeCastOpacityFalloff)) : 1.0f;
    const f32 cast_radius =
        base_cast_radius * (1.0f + std::min(altitude, kMaxAltitudeExpand) * kAltitudeCastWidthExpand);
    const f32 height_scale =
        std::clamp(params.height_px / kAltitudeHeightNormRefPx, kAltitudeHeightNormMin, kAltitudeHeightNormMax);
    const f32 detach_px = altitude > 0.0f ? std::min(altitude * kAltitudeDetachPxPerUnit * height_scale,
                                                     proj.cast_length_px * kMaxAltitudeDetachRatio)
                                          : 0.0f;

    const f32 cast_alpha = proj.cast_opacity * params.opacity_scale * cast_alt_atten;
    if (cast_alpha > kMinShadowOpacity && proj.cast_length_px > 1.0f) {
        const Vec2 cast_origin = params.foot_px + proj.cast_dir_2d * detach_px;
        EmitDirectedShadowQuad(scene, cast_origin, cast_radius, proj.cast_dir_2d, proj.cast_length_px,
                               Vec4{proj.shadow_tint, cast_alpha}, params.viewport, params.depth);
    }
    const f32 sec_alpha = proj.secondary_opacity * params.opacity_scale * cast_alt_atten;
    if (proj.has_secondary && sec_alpha > kMinShadowOpacity && proj.secondary_length_px > 1.0f) {
        const f32 sec_detach =
            altitude > 0.0f ? std::min(detach_px, proj.secondary_length_px * kMaxAltitudeDetachRatio) : 0.0f;
        const Vec2 sec_origin = params.foot_px + proj.secondary_dir_2d * sec_detach;
        EmitDirectedShadowQuad(scene, sec_origin, cast_radius, proj.secondary_dir_2d, proj.secondary_length_px,
                               Vec4{proj.shadow_tint, sec_alpha}, params.viewport, params.depth);
    }
}

} // namespace client::internal
