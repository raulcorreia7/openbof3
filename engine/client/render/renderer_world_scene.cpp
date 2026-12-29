#include <engine/client/render/display_layout.hpp>
#include <engine/core/memory/arena.hpp>

#include "renderer_impl.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace client::internal {
namespace {

constexpr f32 kReferenceAspect = 4.0f / 3.0f;
constexpr f32 kDefaultWorldDistance = 12.0f;
constexpr f32 kDefaultFocalScale = 1.6f;
constexpr f32 kMinCameraDepth = 0.05f;
constexpr f32 kDepthRangeEpsilon = 1e-4f;
constexpr f32 kMinQuatNormSq = 1e-6f;
constexpr u32 kQuadIndexCount = 6u;

using CameraBasis = WorldCameraBasis;

constexpr ModelMatrix4 kIdentityModel{
    1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
};

[[nodiscard]] CameraBasis BuildCameraBasis(const sim::SceneCamera& cam, UVec2 viewport) noexcept {
    CameraBasis basis{};
    basis.target = cam.target;
    basis.distance = cam.distance > 0.0f ? cam.distance : kDefaultWorldDistance;
    basis.near_plane = std::max(kMinCameraDepth, cam.near_plane);
    basis.far_plane = std::max(basis.near_plane + 1.0f, cam.far_plane);

    const f32 aspect = viewport.y > 0u ? static_cast<f32>(viewport.x) / static_cast<f32>(viewport.y) : kReferenceAspect;
    const f32 focal = cam.focal_length > 0.0f ? cam.focal_length : kDefaultFocalScale;
    const Vec2 focals = ResolveSceneCameraFocals(focal, aspect, kReferenceAspect);
    basis.focal_x = focals.x;
    basis.focal_y = focals.y;
    basis.half_focal_x = 0.5f * focals.x;
    basis.half_focal_y = 0.5f * focals.y;
    basis.inv_depth_span = basis.far_plane / (basis.far_plane - basis.near_plane);

    // Build orthonormal camera axes from unit quaternion when provided (right-handed Y-up, -Z forward),
    // falling back to pitch/yaw Euler angles when rotation is unset (zero) or identity with non-zero angles.
    const Vec4 q = cam.rotation;
    const f32 norm_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    const bool has_angles = (cam.angles.x != 0.0f || cam.angles.y != 0.0f || cam.angles.z != 0.0f);
    const bool is_identity_q = (std::abs(q.x) < kDepthRangeEpsilon && std::abs(q.y) < kDepthRangeEpsilon &&
                                std::abs(q.z) < kDepthRangeEpsilon && std::abs(q.w - 1.0f) < kDepthRangeEpsilon);
    constexpr f32 kQuatUnitNormTolerance = 0.1f;
    if (norm_sq > kMinQuatNormSq && std::abs(norm_sq - 1.0f) < kQuatUnitNormTolerance &&
        !(is_identity_q && has_angles)) {
        const f32 xx = q.x * q.x;
        const f32 yy = q.y * q.y;
        const f32 zz = q.z * q.z;
        const f32 xy = q.x * q.y;
        const f32 xz = q.x * q.z;
        const f32 yz = q.y * q.z;
        const f32 wx = q.w * q.x;
        const f32 wy = q.w * q.y;
        const f32 wz = q.w * q.z;
        basis.right = {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy)};
        basis.up = {2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx)};
        basis.forward = {-(2.0f * (xz + wy)), -(2.0f * (yz - wx)), -(1.0f - 2.0f * (xx + yy))};
        basis.eye = {basis.target.x - basis.forward.x * basis.distance,
                     basis.target.y - basis.forward.y * basis.distance,
                     basis.target.z - basis.forward.z * basis.distance};
        return basis;
    }

    const f32 cp = std::cos(cam.angles.x);
    const f32 sp = std::sin(cam.angles.x);
    const f32 cy = std::cos(cam.angles.z);
    const f32 sy = std::sin(cam.angles.z);
    // Right-handed Y-up orbital camera looking at target.
    const Vec3 eye_offset{basis.distance * cp * sy, basis.distance * (-sp), basis.distance * cp * cy};
    const f32 len = std::max(kDepthRangeEpsilon, std::sqrt(eye_offset.x * eye_offset.x + eye_offset.y * eye_offset.y +
                                                           eye_offset.z * eye_offset.z));
    basis.forward = {-eye_offset.x / len, -eye_offset.y / len, -eye_offset.z / len};
    constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
    const Vec3 r{basis.forward.y * kWorldUp.z - basis.forward.z * kWorldUp.y,
                 basis.forward.z * kWorldUp.x - basis.forward.x * kWorldUp.z,
                 basis.forward.x * kWorldUp.y - basis.forward.y * kWorldUp.x};
    const f32 rlen = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
    if (rlen > kDepthRangeEpsilon) {
        basis.right = {r.x / rlen, r.y / rlen, r.z / rlen};
    } else {
        basis.right = {cy, 0.0f, -sy};
    }
    basis.up = {basis.right.y * basis.forward.z - basis.right.z * basis.forward.y,
                basis.right.z * basis.forward.x - basis.right.x * basis.forward.z,
                basis.right.x * basis.forward.y - basis.right.y * basis.forward.x};
    basis.eye = {basis.target.x - basis.forward.x * basis.distance, basis.target.y - basis.forward.y * basis.distance,
                 basis.target.z - basis.forward.z * basis.distance};
    return basis;
}

constexpr usize kTriVertCount = 3u;
constexpr usize kMaxNearClipVerts = 4u;

struct ClipVertex {
    Vec3 cam_pos{0.0f};
    Vec2 uv{0.0f};
    Vec4 color{1.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
};

[[nodiscard]] Vec3 WorldToCameraSpace(const CameraBasis& cam, Vec3 world_pos) noexcept {
    const Vec3 d{world_pos.x - cam.eye.x, world_pos.y - cam.eye.y, world_pos.z - cam.eye.z};
    return {d.x * cam.right.x + d.y * cam.right.y + d.z * cam.right.z, d.x * cam.up.x + d.y * cam.up.y + d.z * cam.up.z,
            d.x * cam.forward.x + d.y * cam.forward.y + d.z * cam.forward.z};
}

[[nodiscard]] bool ProjectCameraSpacePoint(const CameraBasis& cam, Vec3 cam_pos, Vec3& out_ndc) noexcept {
    if (cam_pos.z < cam.near_plane) return false;
    const f32 inv_z = 1.0f / cam_pos.z;
    const f32 sx = 0.5f + cam_pos.x * inv_z * cam.half_focal_x;
    const f32 sy = 0.5f - cam_pos.y * inv_z * cam.half_focal_y;
    const f32 depth = std::clamp((1.0f - cam.near_plane * inv_z) * cam.inv_depth_span, 0.0f, 1.0f);
    out_ndc = {sx, sy, depth};
    return true;
}

[[nodiscard]] ClipVertex LerpClipVertex(const ClipVertex& a, const ClipVertex& b, f32 t) noexcept {
    return {a.cam_pos + (b.cam_pos - a.cam_pos) * t, a.uv + (b.uv - a.uv) * t, a.color + (b.color - a.color) * t,
            a.normal + (b.normal - a.normal) * t};
}

[[nodiscard]] usize ClipTriangleNearPlane(const std::array<ClipVertex, kTriVertCount>& tri, f32 near_z,
                                          std::array<ClipVertex, kMaxNearClipVerts>& out) noexcept {
    usize out_count = 0u;
    for (usize i = 0u; i < kTriVertCount; ++i) {
        const ClipVertex& prev = tri[(i + 2u) % kTriVertCount];
        const ClipVertex& curr = tri[i];
        const bool prev_in = prev.cam_pos.z >= near_z;
        const bool curr_in = curr.cam_pos.z >= near_z;
        if (curr_in != prev_in) {
            const f32 dz = curr.cam_pos.z - prev.cam_pos.z;
            const f32 t =
                std::abs(dz) > kDepthRangeEpsilon ? std::clamp((near_z - prev.cam_pos.z) / dz, 0.0f, 1.0f) : 0.0f;
            ClipVertex clipped = LerpClipVertex(prev, curr, t);
            clipped.cam_pos.z = near_z;
            if (out_count < out.size()) out[out_count++] = clipped;
        }
        if (curr_in && out_count < out.size()) out[out_count++] = curr;
    }
    return out_count;
}

[[nodiscard]] Vec4 TintBlend(Vec4 rgba, sim::BlendMode blend) noexcept {
    constexpr f32 kQuarterAdditiveAlpha = 0.25f;
    if (blend == sim::BlendMode::QuarterAdditive) rgba.w *= kQuarterAdditiveAlpha;
    return rgba;
}

[[nodiscard]] constexpr ScissorRect ToRhiScissor(const sim::SceneScissorRect& s) noexcept {
    return ScissorRect{std::max(0, s.x), std::max(0, s.y), static_cast<u32>(std::max(0, s.w)),
                       static_cast<u32>(std::max(0, s.h))};
}

void EmitProjectedTri(Scene& scene, const ClipVertex& va, const ClipVertex& vb, const ClipVertex& vc,
                      const CameraBasis& cam, Vec2 uv_scale, TextureHandle tex, TextureHandle brightmap,
                      const sim::SceneMesh& mesh) {
    Vec3 pa{};
    Vec3 pb{};
    Vec3 pc{};
    if (!ProjectCameraSpacePoint(cam, va.cam_pos, pa) || !ProjectCameraSpacePoint(cam, vb.cam_pos, pb) ||
        !ProjectCameraSpacePoint(cam, vc.cam_pos, pc)) {
        return;
    }
    scene.Begin(SceneBeginDesc{
        .layer = static_cast<i32>(mesh.layer),
        .image = tex,
        .blend = mesh.blend,
        .depth_test = mesh.depth_test,
        .depth_write = mesh.depth_write,
        .solid_flash = mesh.flash,
        .indexed_quads = false,
        .brightmap = brightmap,
        .has_scissor = mesh.scissor.enabled,
        .scissor = ToRhiScissor(mesh.scissor),
    });
    scene.vertices.push_back({pa, va.uv * uv_scale, va.color, va.normal});
    scene.vertices.push_back({pb, vb.uv * uv_scale, vb.color, vb.normal});
    scene.vertices.push_back({pc, vc.uv * uv_scale, vc.color, vc.normal});
    scene.batches.back().count += kTriangleVertexCount;
}

void EmitTriangle(Scene& scene, const sim::SceneVertex& a, const sim::SceneVertex& b, const sim::SceneVertex& c,
                  const CameraBasis& cam, Vec2 tex_size, TextureHandle tex, TextureHandle brightmap,
                  const sim::SceneMesh& mesh) {
    const std::array<ClipVertex, kTriVertCount> tri{{
        {WorldToCameraSpace(cam, a.position), a.uv, TintBlend(a.color, mesh.blend), a.normal},
        {WorldToCameraSpace(cam, b.position), b.uv, TintBlend(b.color, mesh.blend), b.normal},
        {WorldToCameraSpace(cam, c.position), c.uv, TintBlend(c.color, mesh.blend), c.normal},
    }};
    const bool all_beyond_far =
        tri[0].cam_pos.z > cam.far_plane && tri[1].cam_pos.z > cam.far_plane && tri[2].cam_pos.z > cam.far_plane;
    const bool all_behind_near =
        tri[0].cam_pos.z < cam.near_plane && tri[1].cam_pos.z < cam.near_plane && tri[2].cam_pos.z < cam.near_plane;
    if (all_beyond_far || all_behind_near) return;

    const Vec2 uv_scale = tex ? tex_size : Vec2{1.0f, 1.0f};
    const bool all_in_front =
        tri[0].cam_pos.z >= cam.near_plane && tri[1].cam_pos.z >= cam.near_plane && tri[2].cam_pos.z >= cam.near_plane;
    if (all_in_front) {
        EmitProjectedTri(scene, tri[0], tri[1], tri[2], cam, uv_scale, tex, brightmap, mesh);
        return;
    }
    std::array<ClipVertex, kMaxNearClipVerts> clipped{};
    const usize count = ClipTriangleNearPlane(tri, cam.near_plane, clipped);
    for (usize i = 1u; i + 1u < count; ++i) {
        EmitProjectedTri(scene, clipped[0], clipped[i], clipped[i + 1u], cam, uv_scale, tex, brightmap, mesh);
    }
}

[[nodiscard]] bool ProjectSprite(const sim::SceneSprite& sprite, const CameraBasis& cam, bool has_cam,
                                 const ankerl::unordered_dense::map<u64, WorldTextureSlot>& textures,
                                 ProjectedSprite& out) noexcept {
    UVec2 tex_size{1u, 1u};
    const TextureHandle tex = LookupWorldTexture(textures, sprite.texture_id, &tex_size);
    const Vec2 uv_scale{static_cast<f32>(tex_size.x), static_cast<f32>(tex_size.y)};
    const f32 u0 = (sprite.mirror ? sprite.uv_max.x : sprite.uv_min.x) * uv_scale.x;
    const f32 u1 = (sprite.mirror ? sprite.uv_min.x : sprite.uv_max.x) * uv_scale.x;
    out.uv_min = {u0, sprite.uv_min.y * uv_scale.y};
    out.uv_max = {u1, sprite.uv_max.y * uv_scale.y};
    out.color = TintBlend(sprite.color, sprite.blend);
    out.tex = tex;
    out.brightmap = LookupWorldTexture(textures, sprite.brightmap_id, nullptr);
    out.layer = static_cast<i32>(sprite.layer);
    out.blend = sprite.blend;
    out.depth_test = sprite.depth_test;
    out.depth_write = sprite.depth_write;
    out.flash = sprite.flash;
    out.has_scissor = sprite.scissor.enabled;
    out.scissor = ToRhiScissor(sprite.scissor);

    if (!sprite.world_space || !has_cam) {
        const f32 x0 = sprite.position.x - sprite.pivot.x * sprite.size.x;
        const f32 y0 = sprite.position.y - sprite.pivot.y * sprite.size.y;
        const f32 x1 = x0 + sprite.size.x;
        const f32 y1 = y0 + sprite.size.y;
        out.tl = {x0, y0, 0.0f};
        out.tr = {x1, y0, 0.0f};
        out.br = {x1, y1, 0.0f};
        out.bl = {x0, y1, 0.0f};
        out.sort_depth = 0.0f;
        return true;
    }

    // Orthonormal camera axes keep all 4 billboard corners at anchor_cam.z (1 projection instead of 5).
    const Vec3 anchor_cam = WorldToCameraSpace(cam, sprite.position);
    if (anchor_cam.z < cam.near_plane || anchor_cam.z > cam.far_plane) return false;
    const f32 inv_z = 1.0f / anchor_cam.z;
    const f32 depth = std::clamp((1.0f - cam.near_plane * inv_z) * cam.inv_depth_span, 0.0f, 1.0f);
    const f32 scale_x = inv_z * cam.half_focal_x;
    const f32 scale_y = inv_z * cam.half_focal_y;
    const f32 left = -sprite.pivot.x * sprite.size.x;
    const f32 right = (1.0f - sprite.pivot.x) * sprite.size.x;
    const f32 bottom = -(1.0f - sprite.pivot.y) * sprite.size.y;
    const f32 top = sprite.pivot.y * sprite.size.y;
    const f32 sx_l = 0.5f + (anchor_cam.x + left) * scale_x;
    const f32 sx_r = 0.5f + (anchor_cam.x + right) * scale_x;
    const f32 sy_t = 0.5f - (anchor_cam.y + top) * scale_y;
    const f32 sy_b = 0.5f - (anchor_cam.y + bottom) * scale_y;
    out.tl = {sx_l, sy_t, depth};
    out.tr = {sx_r, sy_t, depth};
    out.br = {sx_r, sy_b, depth};
    out.bl = {sx_l, sy_b, depth};
    out.sort_depth = depth;
    return true;
}

void AppendWorldMeshes(Scene& scene, Span<const sim::SceneMesh> meshes, const CameraBasis& cam,
                       const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures) {
    for (const auto& mesh : meshes) {
        UVec2 tex_size{1u, 1u};
        const TextureHandle tex = LookupWorldTexture(world_textures, mesh.texture_id, &tex_size);
        const TextureHandle brightmap = LookupWorldTexture(world_textures, mesh.brightmap_id, nullptr);
        const Vec2 ts{static_cast<f32>(tex_size.x), static_cast<f32>(tex_size.y)};
        if (!mesh.indices.empty()) {
            for (usize i = 0; i + 2 < mesh.indices.size(); i += kTriVertCount) {
                const u32 i0 = mesh.indices[i];
                const u32 i1 = mesh.indices[i + 1];
                const u32 i2 = mesh.indices[i + 2];
                if (i0 < mesh.vertices.size() && i1 < mesh.vertices.size() && i2 < mesh.vertices.size()) {
                    EmitTriangle(scene, mesh.vertices[i0], mesh.vertices[i1], mesh.vertices[i2], cam, ts, tex,
                                 brightmap, mesh);
                }
            }
        } else {
            for (usize i = 0; i + 2 < mesh.vertices.size(); i += kTriVertCount) {
                EmitTriangle(scene, mesh.vertices[i], mesh.vertices[i + 1], mesh.vertices[i + 2], cam, ts, tex,
                             brightmap, mesh);
            }
        }
    }
}

struct SpriteSortKey {
    i32 layer = 0;
    f32 sort_depth = 0.0f;
    u32 index = 0u;
};

void EmitProjectedSprite(Scene& scene, const ProjectedSprite& sp) {
    constexpr Vec3 kSpriteBillboardNormal{0.0f, 0.35f, 0.94f};
    scene.Begin(SceneBeginDesc{
        .layer = sp.layer,
        .image = sp.tex,
        .blend = sp.blend,
        .depth_test = sp.depth_test,
        .depth_write = sp.depth_write,
        .solid_flash = sp.flash,
        .indexed_quads = false,
        .brightmap = sp.brightmap,
        .has_scissor = sp.has_scissor,
        .scissor = sp.scissor,
    });
    scene.vertices.push_back({sp.tl, {sp.uv_min.x, sp.uv_min.y}, sp.color, kSpriteBillboardNormal});
    scene.vertices.push_back({sp.tr, {sp.uv_max.x, sp.uv_min.y}, sp.color, kSpriteBillboardNormal});
    scene.vertices.push_back({sp.br, {sp.uv_max.x, sp.uv_max.y}, sp.color, kSpriteBillboardNormal});
    scene.vertices.push_back({sp.tl, {sp.uv_min.x, sp.uv_min.y}, sp.color, kSpriteBillboardNormal});
    scene.vertices.push_back({sp.br, {sp.uv_max.x, sp.uv_max.y}, sp.color, kSpriteBillboardNormal});
    scene.vertices.push_back({sp.bl, {sp.uv_min.x, sp.uv_max.y}, sp.color, kSpriteBillboardNormal});
    scene.batches.back().count += kQuadIndexCount;
}

void EmitDirectedShadowQuad(Scene& scene, Vec2 foot_px, f32 radius_px, Vec2 dir_2d, f32 length_px, Vec4 color,
                            UVec2 viewport) {
    const f32 inv_w = 1.0f / static_cast<f32>(std::max(1u, viewport.x));
    const f32 inv_h = 1.0f / static_cast<f32>(std::max(1u, viewport.y));
    const Vec2 perp{-dir_2d.y, dir_2d.x};
    const f32 half_w = radius_px * 0.72f;
    const f32 tip_w = radius_px * 0.45f;
    const Vec2 base_l = foot_px - perp * half_w;
    const Vec2 base_r = foot_px + perp * half_w;
    const Vec2 tip_c = foot_px + dir_2d * length_px;
    const Vec2 tip_l = tip_c - perp * tip_w;
    const Vec2 tip_r = tip_c + perp * tip_w;
    scene.BeginQuads(1, {}, sim::BlendMode::Alpha);
    scene.quad_vertices.push_back({Vec3{base_l.x * inv_w, base_l.y * inv_h, 0.0f}, Vec2{0.5f, 0.5f}, color});
    scene.quad_vertices.push_back({Vec3{base_r.x * inv_w, base_r.y * inv_h, 0.0f}, Vec2{0.5f, 0.5f}, color});
    scene.quad_vertices.push_back({Vec3{tip_r.x * inv_w, tip_r.y * inv_h, 0.0f}, Vec2{0.5f, 0.5f}, color});
    scene.quad_vertices.push_back({Vec3{tip_l.x * inv_w, tip_l.y * inv_h, 0.0f}, Vec2{0.5f, 0.5f}, color});
    scene.batches.back().count += core::kQuadVertexCount;
}

void EmitSpriteWorldShadows(Scene& scene, Span<const ProjectedSprite> projected, const WorldLightingState& lighting) {
    constexpr f32 kContactYAspect = 0.42f;
    constexpr f32 kMinSpritePx = 4.0f;
    constexpr f32 kSpriteRadiusScale = 0.45f;
    constexpr f32 kMinShadowOpacity = 0.01f;
    const f32 view_w = static_cast<f32>(std::max(1u, lighting.viewport.x));
    const f32 view_h = static_cast<f32>(std::max(1u, lighting.viewport.y));
    const f32 inv_w = 1.0f / view_w;
    const f32 inv_h = 1.0f / view_h;
    for (const ProjectedSprite& sp : projected) {
        if (sp.layer < 2 || sp.layer >= kUiOverlayMinLayer || sp.blend != sim::BlendMode::Alpha || sp.flash) continue;
        const f32 width_px = std::abs(sp.br.x - sp.bl.x) * view_w;
        const f32 height_px = std::abs(sp.bl.y - sp.tl.y) * view_h;
        if (width_px < kMinSpritePx || height_px < kMinSpritePx) continue;
        const Vec2 foot_px{0.5f * (sp.bl.x + sp.br.x) * view_w, 0.5f * (sp.bl.y + sp.br.y) * view_h};
        const f32 radius_px = width_px * kSpriteRadiusScale;
        const CharacterShadowProjection proj = SolveCharacterShadow(foot_px, radius_px, height_px, lighting);
        if (proj.contact_opacity > kMinShadowOpacity) {
            const f32 rx = radius_px * inv_w;
            const f32 ry = radius_px * kContactYAspect * inv_h;
            const Vec4 c{proj.shadow_tint, proj.contact_opacity};
            scene.BeginQuads(1, {}, sim::BlendMode::Alpha);
            scene.Rect(Vec2{foot_px.x * inv_w - rx, foot_px.y * inv_h - ry}, Vec2{rx * 2.0f, ry * 2.0f}, c);
        }
        if (proj.cast_opacity > kMinShadowOpacity && proj.cast_length_px > 1.0f) {
            EmitDirectedShadowQuad(scene, foot_px, radius_px, proj.cast_dir_2d, proj.cast_length_px,
                                   Vec4{proj.shadow_tint, proj.cast_opacity}, lighting.viewport);
        }
        if (proj.has_secondary && proj.secondary_opacity > kMinShadowOpacity && proj.secondary_length_px > 1.0f) {
            EmitDirectedShadowQuad(scene, foot_px, radius_px, proj.secondary_dir_2d, proj.secondary_length_px,
                                   Vec4{proj.shadow_tint, proj.secondary_opacity}, lighting.viewport);
        }
    }
}

void AppendWorldSprites(Scene& scene, Span<const sim::SceneSprite> sprites, const CameraBasis& cam, bool has_cam,
                        const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures,
                        const WorldLightingState* lighting) {
    auto& projected = scene.projected_sprites;
    projected.clear();
    if (projected.capacity() < sprites.size()) {
        projected.reserve(sprites.size());
    }
    for (const auto& sprite : sprites) {
        ProjectedSprite item{};
        if (ProjectSprite(sprite, cam, has_cam, world_textures, item)) {
            projected.push_back(item);
        }
    }
    if (projected.empty()) return;
    if (has_cam && lighting != nullptr && lighting->shadows_enabled && !lighting->has_explicit_shadow_casters) {
        EmitSpriteWorldShadows(scene, projected, *lighting);
    }
    scene.vertices.reserve(scene.vertices.size() + projected.size() * kQuadIndexCount);
    if (projected.size() == 1u) {
        EmitProjectedSprite(scene, projected.front());
        return;
    }
    // Sort lightweight 12-byte keys in thread-local scratch arena (0 heap allocs/frame, exact index stability).
    core::ScratchGuard scratch = core::AcquireScratch();
    MutSpan<SpriteSortKey> keys = scratch.Arena().AllocSpanNoZero<SpriteSortKey>(projected.size());
    if (keys.size() == projected.size()) {
        for (usize i = 0u; i < projected.size(); ++i) {
            keys[i] = SpriteSortKey{projected[i].layer, projected[i].sort_depth, static_cast<u32>(i)};
        }
        std::ranges::sort(keys, [](const SpriteSortKey& a, const SpriteSortKey& b) noexcept {
            if (a.layer != b.layer) return a.layer < b.layer;
            if (a.sort_depth != b.sort_depth) return a.sort_depth > b.sort_depth;
            return a.index < b.index;
        });
        for (const auto& key : keys) {
            EmitProjectedSprite(scene, projected[key.index]);
        }
        return;
    }
    for (const auto& sp : projected) {
        EmitProjectedSprite(scene, sp);
    }
}

} // namespace

WorldCameraBasis BuildWorldCameraBasis(const sim::SceneCamera& cam, UVec2 viewport) noexcept {
    return BuildCameraBasis(cam, viewport);
}

ModelMatrix4 NormalizeModelTransform(const ModelMatrix4& raw) noexcept {
    for (const f32 v : raw) {
        if (v != 0.0f) return raw;
    }
    return kIdentityModel;
}

WorldCameraUniform BuildWorldCameraUniform(const WorldCameraBasis& cam, Vec2 uv_scale,
                                           const ModelMatrix4& model) noexcept {
    return WorldCameraUniform{
        Vec4{cam.eye, cam.focal_x},
        Vec4{cam.right, cam.focal_y},
        Vec4{cam.up, cam.near_plane},
        Vec4{cam.forward, cam.far_plane},
        Vec4{uv_scale.x, uv_scale.y, 0.0f, 0.0f},
        model,
    };
}

void FillRetainedMeshVertices(const sim::SceneMesh& mesh, std::vector<Vertex>& out) {
    out.resize(mesh.vertices.size());
    for (usize i = 0u; i < mesh.vertices.size(); ++i) {
        const auto& src = mesh.vertices[i];
        out[i] = Vertex{src.position, src.uv, TintBlend(src.color, mesh.blend), src.normal};
    }
}

TextureHandle LookupWorldTexture(const ankerl::unordered_dense::map<u64, WorldTextureSlot>& map, u64 id,
                                 UVec2* out_size) noexcept {
    if (id == 0u) return {};
    const auto it = map.find(id);
    if (it == map.end()) return {};
    if (out_size != nullptr) *out_size = it->second.texture.size;
    return it->second.texture.handle;
}

bool SyncWorldTextures(Device& device, ankerl::unordered_dense::map<u64, WorldTextureSlot>& cache,
                       Span<const sim::SceneTexture> uploads) {
    usize valid_count = 0u;
    for (const auto& src : uploads) {
        if (src.id == 0u || src.width == 0u || src.height == 0u) continue;
        const usize expected = static_cast<usize>(src.width) * src.height * 4u;
        if (src.rgba8.size() != expected || expected > std::numeric_limits<u32>::max()) return false;
        ++valid_count;
        auto& slot = cache[src.id];
        if (!slot.texture.UploadAsset(device, TextureAssetKey{src.id, src.revision}, {src.width, src.height},
                                      ByteSpan{src.rgba8}, TextureFormat::RGBA8Unorm)) {
            return false;
        }
        slot.revision = src.revision;
        slot.nearest = src.nearest;
    }
    if (cache.size() > valid_count) {
        for (const auto& src : uploads) {
            if (src.id == 0u || src.width == 0u || src.height == 0u) continue;
            if (auto it = cache.find(src.id); it != cache.end()) it->second.seen = true;
        }
        for (auto it = cache.begin(); it != cache.end();) {
            if (!it->second.seen) {
                if (it->second.texture.handle) device.DestroyTexture(it->second.texture.handle);
                it = cache.erase(it);
            } else {
                it->second.seen = false;
                ++it;
            }
        }
    }
    return true;
}

void AppendWorldGeometryWithBasis(Scene& scene, const sim::RenderFrameOutput& frame, const WorldCameraBasis& cam,
                                  bool has_cam,
                                  const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures,
                                  const WorldLightingState* lighting) {
    if (has_cam && !frame.world_meshes.empty()) {
        AppendWorldMeshes(scene, frame.world_meshes, cam, world_textures);
    }
    if (!frame.world_sprites.empty()) {
        AppendWorldSprites(scene, frame.world_sprites, cam, has_cam, world_textures, lighting);
    }
}

void AppendWorldGeometry(Scene& scene, const sim::RenderFrameOutput& frame, UVec2 viewport,
                         const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures) {
    const bool has_cam = frame.camera.active;
    const CameraBasis cam = has_cam ? BuildCameraBasis(frame.camera, viewport) : CameraBasis{};
    AppendWorldGeometryWithBasis(scene, frame, cam, has_cam, world_textures, nullptr);
}

} // namespace client::internal
