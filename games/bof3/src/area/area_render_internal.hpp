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
inline constexpr f32 kTileToWorldUnits = 128.0f;
inline constexpr f32 kUltrawideGuardBand = 0.15f;
inline constexpr f32 kClipEpsilon = 1e-6f;
inline constexpr f32 kMinClipDepth = 0.0f;
inline constexpr f32 kMaxClipDepth = 1.0f;
inline constexpr usize kQuadVertexCount = 4u;
inline constexpr usize kMaxClippedVertices = 5u;
inline constexpr usize kMaxClippedTriangles = 3u;
inline constexpr usize kMinPolygonVertices = 3u;
inline constexpr std::array<usize, kQuadVertexCount> kQuadPerimeterOrder = {0u, 1u, 3u, 2u};
// Eight-way actor facing angles in radians (octant 0 = 3pi/4, stepping by pi/4).
inline constexpr f32 kFacingOctantRad = math::kPi * 0.25f;
inline constexpr std::array<f32, 8> kActorFacingAnglesRad = {
    3.0f * kFacingOctantRad, 4.0f * kFacingOctantRad, 5.0f * kFacingOctantRad,
    6.0f * kFacingOctantRad, 7.0f * kFacingOctantRad, 0.0f,
    kFacingOctantRad,        2.0f * kFacingOctantRad,
};

struct ClipVertex {
    Vec3 cam{};
    Vec2 uv{};
};

struct SemiQuad {
    f32 mean_cam_z = 0.0f;
    usize tri_count = 0u;
    std::array<sim::RenderTriangle, kMaxClippedTriangles> tris{};
};

struct ProjectedQuad {
    std::array<ProjectedPoint, kMaxClippedVertices> pts{};
    std::array<Vec2, kMaxClippedVertices> uvs{};
    usize vertex_count = 0u;
    f32 mean_cam_z = 0.0f;
};

[[nodiscard]] inline BlendMode BlendFromAbr(bool semi, u8 abr) noexcept {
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

[[nodiscard]] inline bool GateActive(const FieldStory& story, u16 gate, u32 initial_chapter, u32 room) {
    if (gate == kGateAlwaysOnA || gate == kGateAlwaysOnB) return true;
    if (gate == kGateAlwaysOff) return false;
    if (gate >= kGateLocalNegatedMin && gate < kGateLocalNegatedMax) {
        const u32 bank = ((gate >> kGateBankShift) & kGateBankMask) + ((gate & kGateLowByteMask) >> kGateSubBankShift);
        return !story.Test(FieldStory::LocalFlag(bank, gate & kGateFlagIndexMask), initial_chapter, room);
    }
    return story.Test(gate, initial_chapter, room);
}

[[nodiscard]] inline u32 BindStaticImage(sim::RenderFrameOutput& frame, u32 width, u32 height, ByteSpan bytes) {
    if (width == 0u || height == 0u || bytes.empty()) return 0u;
    sim::RenderImage img{};
    img.width = width;
    img.height = height;
    img.view = bytes;
    frame.images.push_back(std::move(img));
    return static_cast<u32>(frame.images.size());
}

[[nodiscard]] inline Vec3 RotateYFacing(Vec3 v, u8 direction) noexcept {
    const f32 rad = kActorFacingAnglesRad[direction & kFacingDirectionMask];
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

[[nodiscard]] inline Vec3 WorldToCamera(const FieldCamera& camera, Vec3 world_tile) noexcept {
    const Vec3 local{
        (world_tile.x - camera.target.x) * kTileToWorldUnits,
        (world_tile.z - camera.target.z) * kTileToWorldUnits,
        -(world_tile.y - camera.target.y) * kTileToWorldUnits,
    };
    return {
        camera.row0.x * local.x + camera.row0.y * local.y + camera.row0.z * local.z + camera.offset.x,
        camera.row1.x * local.x + camera.row1.y * local.y + camera.row1.z * local.z + camera.offset.y,
        camera.row2.x * local.x + camera.row2.y * local.y + camera.row2.z * local.z + camera.offset.z + camera.base_z,
    };
}

[[nodiscard]] inline ClipVertex IntersectNearPlane(const ClipVertex& a, const ClipVertex& b, f32 near_z) noexcept {
    const f32 dz = b.cam.z - a.cam.z;
    const f32 t = std::abs(dz) > kClipEpsilon ? std::clamp((near_z - a.cam.z) / dz, 0.0f, 1.0f) : 0.0f;
    return {
        {a.cam.x + (b.cam.x - a.cam.x) * t, a.cam.y + (b.cam.y - a.cam.y) * t, near_z},
        {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t},
    };
}

[[nodiscard]] inline usize ClipQuadAgainstNearPlane(const std::array<ClipVertex, kQuadVertexCount>& poly, f32 near_z,
                                                    std::array<ClipVertex, kMaxClippedVertices>& out) noexcept {
    usize count = 0u;
    const auto emit = [&](const ClipVertex& v) noexcept {
        if (count < kMaxClippedVertices) out[count++] = v;
    };
    for (usize i = 0u; i < kQuadVertexCount; ++i) {
        const ClipVertex& curr = poly[i];
        const ClipVertex& next = poly[(i + 1u) % kQuadVertexCount];
        const bool curr_in = curr.cam.z >= near_z;
        const bool next_in = next.cam.z >= near_z;
        if (curr_in && next_in) {
            emit(next);
        } else if (curr_in) {
            emit(IntersectNearPlane(curr, next, near_z));
        } else if (next_in) {
            emit(IntersectNearPlane(curr, next, near_z));
            emit(next);
        }
    }
    return count;
}

[[nodiscard]] inline bool ProjectQuad(const FieldCamera& camera, const ViewportCanvas& canvas,
                                      const std::array<Vec3, kQuadVertexCount>& verts,
                                      const std::array<Vec2, kQuadVertexCount>& uvs, ProjectedQuad& out) noexcept {
    std::array<ClipVertex, kQuadVertexCount> poly{};
    bool any_inside = false;
    for (usize i = 0u; i < kQuadVertexCount; ++i) {
        const usize src = kQuadPerimeterOrder[i];
        poly[i] = {WorldToCamera(camera, verts[src]), uvs[src]};
        any_inside = any_inside || (poly[i].cam.z >= camera.near_z);
    }
    if (!any_inside) return false;

    std::array<ClipVertex, kMaxClippedVertices> clipped{};
    const usize clipped_count = ClipQuadAgainstNearPlane(poly, camera.near_z, clipped);
    if (clipped_count < kMinPolygonVertices) return false;

    const f32 depth_span = std::max(kClipEpsilon, camera.far_z - camera.near_z);
    f32 min_x = 1.0f + kUltrawideGuardBand;
    f32 max_x = -kUltrawideGuardBand;
    f32 min_y = 1.0f + kUltrawideGuardBand;
    f32 max_y = -kUltrawideGuardBand;
    f32 sum_z = 0.0f;
    for (usize i = 0u; i < clipped_count; ++i) {
        const f32 cam_z = std::max(clipped[i].cam.z, camera.near_z);
        const f32 inv_z = camera.geom_screen / cam_z;
        const f32 px = canvas.CenterX() + clipped[i].cam.x * inv_z;
        const f32 py = canvas.CenterY() + clipped[i].cam.y * inv_z;
        const Vec2 screen{canvas.X(px), canvas.Y(py)};
        const f32 depth = std::clamp((cam_z - camera.near_z) / depth_span, kMinClipDepth, kMaxClipDepth);
        out.pts[i] = {screen, depth, cam_z, true};
        out.uvs[i] = clipped[i].uv;
        min_x = std::min(min_x, screen.x);
        max_x = std::max(max_x, screen.x);
        min_y = std::min(min_y, screen.y);
        max_y = std::max(max_y, screen.y);
        sum_z += cam_z;
    }
    if (max_x <= -kUltrawideGuardBand || min_x >= 1.0f + kUltrawideGuardBand || max_y <= -kUltrawideGuardBand ||
        min_y >= 1.0f + kUltrawideGuardBand) {
        return false;
    }
    out.vertex_count = clipped_count;
    out.mean_cam_z = sum_z / static_cast<f32>(clipped_count);
    return true;
}

inline void EmitQuadTriangles(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads, const ProjectedQuad& pq,
                              const Vec4& color, u32 layer, u32 texture, BlendMode blend, bool semi) {
    if (pq.vertex_count < kMinPolygonVertices) return;
    SemiQuad sq{};
    sq.mean_cam_z = pq.mean_cam_z;
    const usize tri_count = std::min(pq.vertex_count - 2u, kMaxClippedTriangles);
    for (usize i = 0u; i < tri_count; ++i) {
        sim::RenderTriangle tri{};
        tri.a = pq.pts[0].screen;
        tri.b = pq.pts[i + 1u].screen;
        tri.c = pq.pts[i + 2u].screen;
        tri.rgba = color;
        tri.layer = layer;
        tri.texture = texture;
        tri.uv_a = pq.uvs[0];
        tri.uv_b = pq.uvs[i + 1u];
        tri.uv_c = pq.uvs[i + 2u];
        tri.blend = blend;
        tri.z_a = pq.pts[0].depth;
        tri.z_b = pq.pts[i + 1u].depth;
        tri.z_c = pq.pts[i + 2u].depth;
        tri.depth_test = true;
        tri.depth_write = !semi;
        if (semi) {
            sq.tris[sq.tri_count++] = tri;
        } else {
            frame.triangles.push_back(tri);
        }
    }
    if (semi && sq.tri_count > 0u) {
        semi_quads.push_back(sq);
    }
}

usize RenderAreaModels(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads, const FieldMap& area,
                       const FieldCamera& camera, const ViewportCanvas& canvas, const FieldStory& story,
                       Span<const ModelInstance> extra_models);

} // namespace bof3::area_render_detail
