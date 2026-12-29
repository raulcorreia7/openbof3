#include "renderer_scene_state.hpp"

#include <algorithm>

namespace client::internal {

namespace {

constexpr Vec2 kWhite{0.5f, 0.5f};
constexpr f32 kCastBaseWidthRatio = 0.72f;
constexpr f32 kCastTipWidthRatio = 0.45f;
constexpr f32 kMinShadowOpacity = 0.01f;

} // namespace

void EmitDirectedShadowQuad(Scene& scene, Vec2 foot_px, f32 radius_px, Vec2 dir_2d, f32 length_px, Vec4 color,
                            UVec2 viewport) {
    const f32 inv_w = 1.0f / static_cast<f32>(std::max(1u, viewport.x));
    const f32 inv_h = 1.0f / static_cast<f32>(std::max(1u, viewport.y));
    const Vec2 perp{-dir_2d.y, dir_2d.x};
    const Vec2 base_l = foot_px - perp * (radius_px * kCastBaseWidthRatio);
    const Vec2 base_r = foot_px + perp * (radius_px * kCastBaseWidthRatio);
    const Vec2 tip_c = foot_px + dir_2d * length_px;
    const Vec2 tip_l = tip_c - perp * (radius_px * kCastTipWidthRatio);
    const Vec2 tip_r = tip_c + perp * (radius_px * kCastTipWidthRatio);
    scene.BeginQuads(1, {}, sim::BlendMode::Alpha);
    scene.quad_vertices.push_back({Vec3{base_l.x * inv_w, base_l.y * inv_h, 0.0f}, kWhite, color});
    scene.quad_vertices.push_back({Vec3{base_r.x * inv_w, base_r.y * inv_h, 0.0f}, kWhite, color});
    scene.quad_vertices.push_back({Vec3{tip_r.x * inv_w, tip_r.y * inv_h, 0.0f}, kWhite, color});
    scene.quad_vertices.push_back({Vec3{tip_l.x * inv_w, tip_l.y * inv_h, 0.0f}, kWhite, color});
    scene.batches.back().count += core::kQuadVertexCount;
}

void EmitCharacterShadowQuads(Scene& scene, const CharacterShadowQuadParams& params,
                              const WorldLightingState& lighting) {
    const f32 inv_w = 1.0f / static_cast<f32>(std::max(1u, params.viewport.x));
    const f32 inv_h = 1.0f / static_cast<f32>(std::max(1u, params.viewport.y));
    const CharacterShadowProjection proj =
        SolveCharacterShadow(params.foot_px, params.radius_px, params.height_px, lighting);
    if (proj.contact_opacity > kMinShadowOpacity) {
        const f32 rx = params.radius_px * inv_w;
        const f32 ry = params.radius_px * params.contact_y_aspect * inv_h;
        scene.BeginQuads(1, {}, sim::BlendMode::Alpha);
        scene.Rect(Vec2{params.foot_px.x * inv_w - rx, params.foot_px.y * inv_h - ry}, Vec2{rx * 2.0f, ry * 2.0f},
                   Vec4{proj.shadow_tint, proj.contact_opacity * params.opacity_scale});
    }
    if (proj.cast_opacity > kMinShadowOpacity && proj.cast_length_px > 1.0f) {
        EmitDirectedShadowQuad(scene, params.foot_px, params.radius_px, proj.cast_dir_2d, proj.cast_length_px,
                               Vec4{proj.shadow_tint, proj.cast_opacity * params.opacity_scale}, params.viewport);
    }
    if (proj.has_secondary && proj.secondary_opacity > kMinShadowOpacity && proj.secondary_length_px > 1.0f) {
        EmitDirectedShadowQuad(scene, params.foot_px, params.radius_px, proj.secondary_dir_2d, proj.secondary_length_px,
                               Vec4{proj.shadow_tint, proj.secondary_opacity * params.opacity_scale}, params.viewport);
    }
}

} // namespace client::internal
