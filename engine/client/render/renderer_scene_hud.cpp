#include <engine/client/editor/platform.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/core/math/color.hpp>
#include <engine/core/memory/arena.hpp>

#include "renderer_scene_state.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace client::internal {

namespace {

constexpr Vec2 kWhite{0.5f, 0.5f};
constexpr f32 kLabelMaxRightNorm = 0.99f;
constexpr f32 kFallbackMonoAdvance = 0.6f;
constexpr f32 kFallbackAscentRatio = 0.85f;
constexpr f32 kLabelShadowLumaThreshold = 0.35f;
constexpr f32 kParticleAdditiveEmissiveThreshold = 0.25f;

[[nodiscard]] f32 RibbonEdgeTaper(i32 raw_kind, f32 v) noexcept {
    const bool is_ribbon = raw_kind == static_cast<i32>(ParticleKind::LightBeam) ||
                           raw_kind == static_cast<i32>(ParticleKind::LightningBolt) ||
                           raw_kind == static_cast<i32>(ParticleKind::SlashArc);
    constexpr f32 kEdgeOpacity = 0.72f;
    constexpr f32 kCenterBoost = 0.28f;
    return is_ribbon ? (kEdgeOpacity + kCenterBoost * (1.0f - std::abs(v * 2.0f - 1.0f))) : 1.0f;
}

void EmitWeatherParticleQuads(Scene& scene, WeatherParticlePool& pool, f32 view_w, f32 view_h) {
    if (pool.ActiveCount() == 0u) return;
    const usize max_verts = pool.ActiveCount() * kVerticesPerWeatherParticle;
    core::ScratchGuard scratch = core::AcquireScratch();
    core::MutSpan<WeatherParticleVertex> pverts = scratch.Arena().AllocSpanNoZero<WeatherParticleVertex>(max_verts);
    std::vector<WeatherParticleVertex> fallback_verts{};
    if (pverts.size() < max_verts) {
        fallback_verts.resize(max_verts);
        pverts = core::MutSpan<WeatherParticleVertex>{fallback_verts};
    }
    if (pverts.size() < kVerticesPerWeatherParticle) return;

    const usize written = pool.FillParticleVertices(pverts, view_w, view_h);
    const f32 inv_w = 1.0f / view_w;
    const f32 inv_h = 1.0f / view_h;
    constexpr i32 kParticleLayer = 6;
    constexpr Vec3 kParticleNormal{0.0f, 0.0f, 1.0f};
    constexpr f32 kCellSizeF = static_cast<f32>(kParticleAtlasCellSize);
    constexpr f32 kHalfTexelInset = 0.5f;
    const bool use_atlas = static_cast<bool>(scene.particle_atlas_tex);

    for (usize i = 0u; i + core::kQuadVertexCount <= written; i += core::kQuadVertexCount) {
        const WeatherParticleVertex& v0 = pverts[i];
        const sim::BlendMode blend =
            v0.emissive > kParticleAdditiveEmissiveThreshold ? sim::BlendMode::Additive : sim::BlendMode::Alpha;
        scene.BeginQuads(kParticleLayer, use_atlas ? scene.particle_atlas_tex : TextureHandle{}, blend);
        if (use_atlas) {
            scene.batches.back().use_nearest_sampler = false;
            const i32 raw_kind =
                std::clamp(static_cast<i32>(std::floor(v0.kind)), 0, static_cast<i32>(kParticleKindCount) - 1);
            const u32 cell = ResolveParticleAtlasCell(static_cast<ParticleKind>(raw_kind));
            const u32 col_idx = cell % kParticleAtlasCols;
            const u32 row_idx = cell / kParticleAtlasCols;
            const f32 col = static_cast<f32>(col_idx);
            const f32 row = static_cast<f32>(row_idx);
            const f32 u0 = col * kCellSizeF + kHalfTexelInset;
            const f32 u1 = (col + 1.0f) * kCellSizeF - kHalfTexelInset;
            const f32 vt0 = row * kCellSizeF + kHalfTexelInset;
            const f32 vt1 = (row + 1.0f) * kCellSizeF - kHalfTexelInset;
            for (usize c = 0u; c < core::kQuadVertexCount; ++c) {
                const WeatherParticleVertex& pv = pverts[i + c];
                const Vec2 texel{u0 + (u1 - u0) * pv.u, vt0 + (vt1 - vt0) * pv.v};
                const f32 taper = RibbonEdgeTaper(raw_kind, pv.v);
                scene.quad_vertices.push_back(Vertex{Vec3{pv.x * inv_w, pv.y * inv_h, 0.0f}, texel,
                                                     Vec4{pv.r, pv.g, pv.b, pv.a * taper}, kParticleNormal});
            }
        } else {
            for (usize c = 0u; c < core::kQuadVertexCount; ++c) {
                const WeatherParticleVertex& pv = pverts[i + c];
                scene.quad_vertices.push_back(Vertex{Vec3{pv.x * inv_w, pv.y * inv_h, 0.0f}, kWhite,
                                                     Vec4{pv.r, pv.g, pv.b, pv.a}, kParticleNormal});
            }
        }
        scene.batches.back().count += core::kQuadVertexCount;
    }
}

} // namespace

bool Scene::Label(GlyphAtlas& atlas, const sim::RenderLabel& label, Vec2 viewport, Caption& cached) {
    if (label.text.empty()) return true;
    if (label.text != cached.text) {
        cached.run = atlas.shaper.ShapeUtf8(label.text);
        cached.text = label.text;
    }
    const auto& run = cached.run;
    if (run.glyphs.empty()) return false;
    f32 mono_advance = 0.0f;
    if (label.monospace) {
        for (const auto& shaped : run.glyphs) mono_advance = std::max(mono_advance, shaped.x_advance);
        if (mono_advance <= 0.0f) mono_advance = kFallbackMonoAdvance * static_cast<f32>(kFontSize);
    }
    const f32 effective_total_advance =
        label.monospace ? (mono_advance * static_cast<f32>(run.glyphs.size())) : run.total_advance_x;
    const f32 available = std::max(0.0f, kLabelMaxRightNorm - label.x) * viewport.x;
    const f32 scale =
        std::min(label.height * viewport.y / kFontSize, available / std::max(1.0f, effective_total_advance));
    const FontMetrics fm = atlas.shaper.Metrics();
    const f32 ascent_px = fm.ascent > 0.0f ? fm.ascent : (kFallbackAscentRatio * static_cast<f32>(kFontSize));
    const Vec2 origin{label.x * viewport.x, label.y * viewport.y + ascent_px * scale};
    BeginQuads(static_cast<i32>(label.layer));
    const bool shadowed = label.has_explicit_shadow
                              ? label.shadow_enabled
                              : (std::max({label.rgba.x, label.rgba.y, label.rgba.z}) > kLabelShadowLumaThreshold);
    const auto emit_run = [&](Vec2 shadow_shift, Vec4 color) {
        Vec2 pen = origin;
        for (const auto& shaped : run.glyphs) {
            const auto glyph = atlas.Find(shaped.glyph_id, shaped.font_index);
            if (!glyph) return false;
            const f32 cell_pad_x = label.monospace ? (0.5f * std::max(0.0f, mono_advance - shaped.x_advance)) : 0.0f;
            const Vec2 offset{shaped.x_offset + cell_pad_x, -shaped.y_offset};
            const Vec2 pos = pen + (offset + glyph->bearing) * scale;
            if (glyph->size.x > 0 && glyph->size.y > 0) {
                Rect((math::Round(pos) + shadow_shift) / viewport, glyph->size * scale / viewport, color, glyph->origin,
                     glyph->size);
            }
            const f32 adv_x = label.monospace ? mono_advance : shaped.x_advance;
            pen += Vec2{adv_x, -shaped.y_advance} * scale;
        }
        return true;
    };
    const f32 shadow_px = std::max(1.0f, std::round(scale));
    constexpr f32 kShadowAlphaScale = 0.88f;
    const Vec4 default_shadow{0.0f, 0.0f, 0.0f, label.rgba.w * kShadowAlphaScale};
    const Vec4 shadow_rgba =
        (label.has_explicit_shadow && label.shadow_rgba.w > 0.0f) ? label.shadow_rgba : default_shadow;
    if (shadowed && !emit_run({shadow_px, shadow_px}, shadow_rgba)) {
        return false;
    }
    if (label.bold) {
        const f32 bold_shift_x = std::max(1.0f, std::round(scale * 0.5f));
        if (!emit_run({bold_shift_x, 0.0f}, label.rgba)) return false;
    }
    return emit_run({0.0f, 0.0f}, label.rgba);
}

void Scene::AppendFxGeometry(const VisualFxSystem& fx, WeatherParticlePool& pool, UVec2 viewport,
                             const WorldLightingState* lighting, f32 dt_sec) {
    local_lights.Clear();
    const f32 view_w = static_cast<f32>(std::max(1u, viewport.x));
    const f32 view_h = static_cast<f32>(std::max(1u, viewport.y));
    const f32 inv_w = 1.0f / view_w;
    const f32 inv_h = 1.0f / view_h;

    for (const LocalLightSlot& light : fx.LocalLights()) {
        if (!light.active) continue;
        local_lights.Push(Vec4{light.position.x, light.position.y, light.position.z, light.radius},
                          Vec4{light.linear_color.x, light.linear_color.y, light.linear_color.z, light.intensity});
    }
    if (pool.HasActiveLights()) {
        std::array<ParticleLight, kMaxWeatherParticleLights> plights{};
        const usize pcount = pool.FillParticleLights(plights, Vec2{view_w, view_h});
        for (usize i = 0u; i < pcount; ++i) {
            const Vec3 srgb = UnpackRgb24(plights[i].color_rgb);
            local_lights.Push(Vec4{plights[i].x, plights[i].y, plights[i].view_z, plights[i].radius},
                              Vec4{core::SrgbToLinear(srgb.x), core::SrgbToLinear(srgb.y), core::SrgbToLinear(srgb.z),
                                   plights[i].intensity});
        }
    }

    constexpr f32 kShadowYAspect = 0.45f;
    constexpr f32 kMaxShadowAlpha = 0.52f;
    for (const ShadowCasterDesc& caster : fx.ShadowCasters()) {
        if (!caster.active || caster.radius <= 0.0f) continue;
        const Vec2 foot_px{caster.foot_pos.x, caster.foot_pos.y};
        const f32 caster_opacity = std::clamp(caster.opacity, 0.0f, 1.0f);
        if (lighting != nullptr && lighting->shadows_enabled) {
            const f32 height_px = caster.height > 0.0f ? caster.height : caster.radius * 2.0f;
            EmitCharacterShadowQuads(*this,
                                     CharacterShadowQuadParams{.foot_px = foot_px,
                                                               .radius_px = caster.radius,
                                                               .height_px = height_px,
                                                               .opacity_scale = caster_opacity,
                                                               .contact_y_aspect = kShadowYAspect,
                                                               .viewport = viewport,
                                                               .entity_id = caster.entity_id,
                                                               .dt_sec = dt_sec,
                                                               .grounded = caster.grounded},
                                     *lighting);
            continue;
        }
        if (!caster.grounded || lighting != nullptr) continue;
        const f32 rx = caster.radius * inv_w;
        const f32 ry = caster.radius * kShadowYAspect * inv_h;
        BeginQuads(1, {}, sim::BlendMode::Alpha);
        Rect(Vec2{foot_px.x * inv_w - rx, foot_px.y * inv_h - ry}, Vec2{rx * 2.0f, ry * 2.0f},
             Vec4{0.0f, 0.0f, 0.0f, caster_opacity * kMaxShadowAlpha});
    }

    EmitWeatherParticleQuads(*this, pool, view_w, view_h);
}

bool Capture(Device& device, const Texture& target, cstr path) {
    std::vector<byte> pixels;
    constexpr usize kRgbaBytesPerPixel = 4u;
    const auto expected = static_cast<usize>(target.size.x) * target.size.y * kRgbaBytesPerPixel;
    return device.DownloadTextureRgba8(target.handle, pixels) && pixels.size() == expected &&
           SavePngRgba8(path, target.size.x, target.size.y, pixels);
}

} // namespace client::internal
