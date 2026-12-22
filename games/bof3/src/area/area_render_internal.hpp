#pragma once

#include "area/area_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3::area_render_detail {

using sim::BlendMode;

inline constexpr u32 kTilePixels = 16u;
inline constexpr f32 kTwoPi = 6.28318530717958647692f;
// Retail g_ActorFacingAngles[8] (src/engine/game/00/data.c) in 4096-unit PS1 angles.
inline constexpr std::array<u16, 8> kActorFacingAngles = {
    0x0600u, 0x0800u, 0x0A00u, 0x0C00u, 0x0E00u, 0x0000u, 0x0200u, 0x0400u,
};

struct SemiQuad {
    f32 mean_cam_z = 0.0f;
    sim::RenderTriangle t0{};
    sim::RenderTriangle t1{};
};

struct ProjectedQuad {
    std::array<ProjectedPoint, 4> pts{};
    f32 mean_cam_z = 0.0f;
};

[[nodiscard]] inline BlendMode blend_from_abr(bool semi, u8 abr) noexcept {
    if (!semi) return BlendMode::Alpha;
    switch (abr & 3u) {
    case 1u:
        return BlendMode::Additive;
    case 2u:
        return BlendMode::Subtractive;
    case 3u:
        return BlendMode::QuarterAdditive;
    default:
        return BlendMode::Alpha;
    }
}

[[nodiscard]] inline bool gate_active(const FieldStory& story, u16 gate, u32 initial_chapter, u32 room) {
    if (gate == 0x4001u || gate == 0xfc01u) return true;
    if (gate == 0x4000u) return false;
    if (gate >= 0x2000u && gate < 0x4000u) {
        const u32 bank = ((gate >> 8u) & 31u) + ((gate & 255u) >> 6u);
        return !story.test(FieldStory::local_flag(bank, gate & 63u), initial_chapter, room);
    }
    return story.test(gate, initial_chapter, room);
}

[[nodiscard]] inline u32 bind_static_image(sim::RenderFrameOutput& frame, u32 width, u32 height, ByteSpan bytes) {
    if (width == 0u || height == 0u || bytes.empty()) return 0u;
    sim::RenderImage img{};
    img.width = width;
    img.height = height;
    img.view = bytes;
    frame.images.push_back(std::move(img));
    return static_cast<u32>(frame.images.size());
}

[[nodiscard]] inline Vec3 rotate_y_facing(Vec3 v, u8 direction) noexcept {
    const f32 rad = static_cast<f32>(kActorFacingAngles[direction & 7u]) * (kTwoPi / 4096.0f);
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

[[nodiscard]] inline bool project_quad(const FieldCamera& camera, const PsxCanvas& canvas,
                                       const std::array<Vec3, 4>& verts, ProjectedQuad& out) noexcept {
    f32 min_x = 1e9f;
    f32 max_x = -1e9f;
    f32 min_y = 1e9f;
    f32 max_y = -1e9f;
    f32 sum_z = 0.0f;
    for (usize j = 0; j < 4; ++j) {
        out.pts[j] = camera.project(verts[j], canvas);
        if (!out.pts[j].visible) return false;
        min_x = std::min(min_x, out.pts[j].screen.x);
        max_x = std::max(max_x, out.pts[j].screen.x);
        min_y = std::min(min_y, out.pts[j].screen.y);
        max_y = std::max(max_y, out.pts[j].screen.y);
        sum_z += out.pts[j].cam_z;
    }
    if (max_x <= 0.0f || min_x >= 1.0f || max_y <= 0.0f || min_y >= 1.0f) return false;
    out.mean_cam_z = sum_z * 0.25f;
    return true;
}

inline void emit_quad_triangles(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads,
                                const ProjectedQuad& pq, const std::array<Vec2, 4>& uvs, const Vec4& color, u32 layer,
                                u32 texture, BlendMode blend, bool semi) {
    sim::RenderTriangle t0{};
    t0.a = pq.pts[0].screen;
    t0.b = pq.pts[1].screen;
    t0.c = pq.pts[2].screen;
    t0.rgba = color;
    t0.layer = layer;
    t0.texture = texture;
    t0.uv_a = uvs[0];
    t0.uv_b = uvs[1];
    t0.uv_c = uvs[2];
    t0.blend = blend;
    t0.z_a = pq.pts[0].depth;
    t0.z_b = pq.pts[1].depth;
    t0.z_c = pq.pts[2].depth;
    t0.depth_test = true;
    t0.depth_write = !semi;

    sim::RenderTriangle t1 = t0;
    t1.a = pq.pts[1].screen;
    t1.b = pq.pts[3].screen;
    t1.c = pq.pts[2].screen;
    t1.uv_a = uvs[1];
    t1.uv_b = uvs[3];
    t1.uv_c = uvs[2];
    t1.z_a = pq.pts[1].depth;
    t1.z_b = pq.pts[3].depth;
    t1.z_c = pq.pts[2].depth;

    if (semi) {
        semi_quads.push_back({pq.mean_cam_z, t0, t1});
    } else {
        frame.triangles.push_back(t0);
        frame.triangles.push_back(t1);
    }
}

usize render_area_models(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads, const FieldMap& area,
                         const FieldCamera& camera, const PsxCanvas& canvas, const FieldStory& story,
                         Span<const ModelInstance> extra_models);

} // namespace bof3::area_render_detail
