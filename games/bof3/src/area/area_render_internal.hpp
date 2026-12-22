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
inline constexpr u8 kFacingDirectionMask = 0x07u;
inline constexpr u8 kAbrModeMask = 0x03u;
inline constexpr u8 kAbrAdditive = 1u;
inline constexpr u8 kAbrSubtractive = 2u;
inline constexpr u8 kAbrQuarterAdditive = 3u;
inline constexpr u16 kGateAlwaysOnA = 0x4001u;
inline constexpr u16 kGateAlwaysOnB = 0xFC01u;
inline constexpr u16 kGateAlwaysOff = 0x4000u;
inline constexpr u16 kGateLocalNegatedMin = 0x2000u;
inline constexpr u16 kGateLocalNegatedMax = 0x4000u;
inline constexpr u32 kGateBankShift = 8u;
inline constexpr u32 kGateBankMask = 31u;
inline constexpr u32 kGateLowByteMask = 255u;
inline constexpr u32 kGateSubBankShift = 6u;
inline constexpr u32 kGateFlagIndexMask = 63u;
inline constexpr f32 kProjectionSentinelCoord = 1e9f;
inline constexpr usize kQuadVertexCount = 4u;
inline constexpr f32 kQuadVertexAverageScale = 0.25f;
// Eight-way actor facing angles in radians (octant 0 = 3pi/4, stepping by pi/4).
inline constexpr f32 kFacingOctantRad = math::kPi * 0.25f;
inline constexpr std::array<f32, 8> kActorFacingAnglesRad = {
    3.0f * kFacingOctantRad, 4.0f * kFacingOctantRad, 5.0f * kFacingOctantRad,
    6.0f * kFacingOctantRad, 7.0f * kFacingOctantRad, 0.0f,
    kFacingOctantRad,        2.0f * kFacingOctantRad,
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
    switch (abr & kAbrModeMask) {
    case kAbrAdditive:
        return BlendMode::Additive;
    case kAbrSubtractive:
        return BlendMode::Subtractive;
    case kAbrQuarterAdditive:
        return BlendMode::QuarterAdditive;
    default:
        return BlendMode::Alpha;
    }
}

[[nodiscard]] inline bool gate_active(const FieldStory& story, u16 gate, u32 initial_chapter, u32 room) {
    if (gate == kGateAlwaysOnA || gate == kGateAlwaysOnB) return true;
    if (gate == kGateAlwaysOff) return false;
    if (gate >= kGateLocalNegatedMin && gate < kGateLocalNegatedMax) {
        const u32 bank = ((gate >> kGateBankShift) & kGateBankMask) + ((gate & kGateLowByteMask) >> kGateSubBankShift);
        return !story.test(FieldStory::local_flag(bank, gate & kGateFlagIndexMask), initial_chapter, room);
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
    const f32 rad = kActorFacingAnglesRad[direction & kFacingDirectionMask];
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

[[nodiscard]] inline bool project_quad(const FieldCamera& camera, const ViewportCanvas& canvas,
                                       const std::array<Vec3, 4>& verts, ProjectedQuad& out) noexcept {
    f32 min_x = kProjectionSentinelCoord;
    f32 max_x = -kProjectionSentinelCoord;
    f32 min_y = kProjectionSentinelCoord;
    f32 max_y = -kProjectionSentinelCoord;
    f32 sum_z = 0.0f;
    for (usize j = 0; j < kQuadVertexCount; ++j) {
        out.pts[j] = camera.project(verts[j], canvas);
        if (!out.pts[j].visible) return false;
        min_x = std::min(min_x, out.pts[j].screen.x);
        max_x = std::max(max_x, out.pts[j].screen.x);
        min_y = std::min(min_y, out.pts[j].screen.y);
        max_y = std::max(max_y, out.pts[j].screen.y);
        sum_z += out.pts[j].cam_z;
    }
    if (max_x <= 0.0f || min_x >= 1.0f || max_y <= 0.0f || min_y >= 1.0f) return false;
    out.mean_cam_z = sum_z * kQuadVertexAverageScale;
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
                         const FieldCamera& camera, const ViewportCanvas& canvas, const FieldStory& story,
                         Span<const ModelInstance> extra_models);

} // namespace bof3::area_render_detail
