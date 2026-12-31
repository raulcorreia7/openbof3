#include <engine/client/render/display_layout.hpp>
#include <engine/core/hash.hpp>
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

[[nodiscard]] constexpr ScissorRect ToRhiScissor(const sim::SceneScissorRect& s) noexcept {
    return ScissorRect{std::max(0, s.x), std::max(0, s.y), static_cast<u32>(std::max(0, s.w)),
                       static_cast<u32>(std::max(0, s.h))};
}

void EmitProjectedTri(Scene& scene, const ClipVertex& va, const ClipVertex& vb, const ClipVertex& vc,
                      const CameraBasis& cam, Vec2 uv_scale, TextureHandle tex, TextureHandle brightmap,
                      const sim::SceneMesh& mesh, usize source_world_mesh) {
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
        .source_world_mesh = source_world_mesh,
    });
    scene.vertices.push_back({pa, va.uv * uv_scale, va.color, va.normal});
    scene.vertices.push_back({pb, vb.uv * uv_scale, vb.color, vb.normal});
    scene.vertices.push_back({pc, vc.uv * uv_scale, vc.color, vc.normal});
    scene.batches.back().count += kTriangleVertexCount;
}

void EmitTriangle(Scene& scene, const sim::SceneVertex& a, const sim::SceneVertex& b, const sim::SceneVertex& c,
                  const CameraBasis& cam, Vec2 tex_size, TextureHandle tex, TextureHandle brightmap,
                  const sim::SceneMesh& mesh, usize source_world_mesh) {
    const std::array<ClipVertex, kTriVertCount> tri{{
        {WorldToCameraSpace(cam, a.position), a.uv, ApplyBlendColor(a.color, mesh.blend), a.normal},
        {WorldToCameraSpace(cam, b.position), b.uv, ApplyBlendColor(b.color, mesh.blend), b.normal},
        {WorldToCameraSpace(cam, c.position), c.uv, ApplyBlendColor(c.color, mesh.blend), c.normal},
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
        EmitProjectedTri(scene, tri[0], tri[1], tri[2], cam, uv_scale, tex, brightmap, mesh, source_world_mesh);
        return;
    }
    std::array<ClipVertex, kMaxNearClipVerts> clipped{};
    const usize count = ClipTriangleNearPlane(tri, cam.near_plane, clipped);
    for (usize i = 1u; i + 1u < count; ++i) {
        EmitProjectedTri(scene, clipped[0], clipped[i], clipped[i + 1u], cam, uv_scale, tex, brightmap, mesh,
                         source_world_mesh);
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
    out.color = ApplyBlendColor(sprite.color, sprite.blend);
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
    for (usize mesh_idx = 0u; mesh_idx < meshes.size(); ++mesh_idx) {
        const auto& mesh = meshes[mesh_idx];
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
                                 brightmap, mesh, mesh_idx);
                }
            }
        } else {
            for (usize i = 0; i + 2 < mesh.vertices.size(); i += kTriVertCount) {
                EmitTriangle(scene, mesh.vertices[i], mesh.vertices[i + 1], mesh.vertices[i + 2], cam, ts, tex,
                             brightmap, mesh, mesh_idx);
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

constexpr u8 kUnclassifiedClass = kDrawMetaRenderClassUnclassified;
constexpr u8 kTerrainClass = kDrawMetaRenderClassTerrain;
constexpr u8 kRaisedPropClass = kDrawMetaRenderClassRaisedProp;
constexpr u8 kActorClass = kDrawMetaRenderClassActor;
constexpr u8 kEffectClass = kDrawMetaRenderClassEffect;
constexpr u8 kWaterClass = kDrawMetaRenderClassWater;
constexpr u8 kFlagNoBloom = contract::kDrawMetaFlagNoBloom;
constexpr u8 kFlagGrounded = contract::kDrawMetaFlagGrounded;
constexpr u8 kFlagOccluder = contract::kDrawMetaFlagOccluder;
constexpr u8 kFlagWidescreenStaged = contract::kDrawMetaFlagWidescreenStaged;
constexpr f32 kShadowDepthBias = 1e-4f;
constexpr f32 kShadowEdgeFadeMarginPx = 24.0f;
constexpr f32 kShadowMinOpacityScale = 1e-3f;
constexpr f32 kMinCasterAlpha = 0.01f;
constexpr f32 kMaxContactWidthToBodyRatio = 1.35f;
constexpr f32 kMaxFrameDtSec = 0.1f;
constexpr f32 kSmoothstepCoeffA = 3.0f;

[[nodiscard]] f32 SmoothstepF(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 span = edge1 - edge0;
    if (std::abs(span) < kDepthRangeEpsilon) return x >= edge1 ? 1.0f : 0.0f;
    const f32 t = std::clamp((x - edge0) / span, 0.0f, 1.0f);
    return t * t * (kSmoothstepCoeffA - 2.0f * t);
}

[[nodiscard]] constexpr bool IsNonSpriteDrawMeta(const contract::DrawMeta& meta) noexcept {
    if ((meta.draw_id & kMeshDrawIdTagMask) != 0u) return true;
    if (meta.render_class == kUnclassifiedClass || meta.render_class == kTerrainClass ||
        meta.render_class == kWaterClass) {
        return true;
    }
    return meta.render_class == kRaisedPropClass && (meta.flags & kFlagOccluder) != 0u;
}

[[nodiscard]] const contract::DrawMeta* FindSpriteDrawMeta(const ProjectedSpriteMeta& sp_meta, usize total_sprites,
                                                           Span<const contract::DrawMeta> draw_meta) noexcept {
    const contract::DrawMeta* exact_non_actor = nullptr;
    if (sp_meta.texture_id != 0u) {
        const u64 tagged_tex_id = kSpriteDrawIdTag | (sp_meta.texture_id & kDrawIdPayloadMask);
        const u64 low48_tex = sp_meta.texture_id & kDrawIdLow48Mask;
        for (const auto& meta : draw_meta) {
            if (IsNonSpriteDrawMeta(meta)) continue;
            const bool exact = (meta.draw_id == sp_meta.texture_id || meta.draw_id == tagged_tex_id);
            const bool low48 = (low48_tex != 0u && (meta.draw_id & kDrawIdLow48Mask) == low48_tex);
            if (!exact && !low48) continue;
            if (meta.render_class == kActorClass) return &meta;
            if (exact && exact_non_actor == nullptr) {
                exact_non_actor = &meta;
            }
        }
    }
    if (exact_non_actor != nullptr) return exact_non_actor;

    // 1:1 sprite-only positional table (matches typed sprite draw_id batches alongside tagged mesh metadata).
    usize sprite_only_count = 0u;
    const contract::DrawMeta* positional_match = nullptr;
    for (const auto& meta : draw_meta) {
        if (IsNonSpriteDrawMeta(meta)) continue;
        if (sprite_only_count == sp_meta.source_index) {
            positional_match = &meta;
        }
        ++sprite_only_count;
    }
    if (sprite_only_count == total_sprites && positional_match != nullptr) {
        return positional_match;
    }

    for (const auto& meta : draw_meta) {
        if (IsNonSpriteDrawMeta(meta)) continue;
        if ((meta.render_class == kActorClass || meta.render_class == kEffectClass) &&
            meta.draw_id == static_cast<u64>(sp_meta.source_index)) {
            return &meta;
        }
    }
    return nullptr;
}

[[nodiscard]] bool IsGroundedActorMeta(const contract::DrawMeta* meta) noexcept {
    if (meta == nullptr) return true;
    if (meta->render_class != kActorClass) return false;
    if ((meta->flags & kFlagGrounded) != 0u) return true;
    return (meta->flags & kFlagNoBloom) == 0u;
}

struct SpriteWorldShadowInput {
    Span<const ProjectedSprite> projected{};
    Span<const ProjectedSpriteMeta> sprite_meta{};
    Span<const f32> wing_alphas{};
    usize total_sprites = 0u;
    Span<const contract::DrawMeta> draw_meta{};
    const CameraBasis& cam;
    const WorldLightingState& lighting;
    f32 dt_sec = 0.0f;
};

void EmitSpriteWorldShadows(Scene& scene, const SpriteWorldShadowInput& in) {
    constexpr f32 kContactYAspect = 0.42f;
    constexpr f32 kMinSpritePx = 4.0f;
    constexpr f32 kMinSpriteRampMult = 2.5f;
    constexpr f32 kSpriteRadiusScale = 0.45f;
    const f32 view_w = static_cast<f32>(std::max(1u, in.lighting.viewport.x));
    const f32 view_h = static_cast<f32>(std::max(1u, in.lighting.viewport.y));

    WorldLightingState shadow_lighting = in.lighting;
    if (!shadow_lighting.camera_anchor.valid) {
        shadow_lighting.camera_anchor = BuildWorldCameraAnchor(
            in.cam.target, in.cam.right, in.cam.forward, in.cam.distance, in.cam.half_focal_x, in.cam.half_focal_y);
    }

    core::ScratchGuard scratch = core::AcquireScratch();
    const usize sprite_slots = std::max<usize>(1u, in.total_sprites);
    MutSpan<u8> emitted_source = scratch.Arena().AllocSpanNoZero<u8>(sprite_slots);
    std::ranges::fill(emitted_source, u8{0u});

    for (usize i = 0u; i < in.projected.size(); ++i) {
        const ProjectedSprite& first_sp = in.projected[i];
        const ProjectedSpriteMeta& first_meta = in.sprite_meta[i];
        if (first_sp.layer < 2 || first_sp.layer >= kUiOverlayMinLayer || first_sp.blend != sim::BlendMode::Alpha) {
            continue;
        }
        const usize src_idx = first_meta.source_index;
        if (src_idx < emitted_source.size()) {
            if (emitted_source[src_idx] != 0u) continue;
            emitted_source[src_idx] = 1u;
        }

        // Unify parent and shadow-inheriting composed attachments into ONE cohesive entity shadow,
        // keeping contact footprint tied to the grounded body while wings widen the soft directional cast.
        bool has_caster = false;
        bool has_body = false;
        usize anchor_idx = i;
        f32 min_x = 0.0f;
        f32 max_x = 0.0f;
        f32 min_y = 0.0f;
        f32 max_y = 0.0f;
        f32 body_min_x = 0.0f;
        f32 body_max_x = 0.0f;
        f32 max_caster_alpha = 0.0f;
        for (usize j = i; j < in.projected.size(); ++j) {
            const ProjectedSpriteMeta& pmeta = in.sprite_meta[j];
            if (pmeta.source_index != src_idx) continue;
            const ProjectedSprite& part = in.projected[j];
            if (part.layer < 2 || part.layer >= kUiOverlayMinLayer || part.blend != sim::BlendMode::Alpha) continue;
            if (!pmeta.inherit_shadow || pmeta.tint_alpha <= kMinCasterAlpha) continue;
            const f32 p_min_x = std::min(part.bl.x, part.br.x);
            const f32 p_max_x = std::max(part.bl.x, part.br.x);
            const f32 p_min_y = std::min(part.tl.y, part.bl.y);
            const f32 p_max_y = std::max(part.tl.y, part.bl.y);
            if (!has_caster) {
                has_caster = true;
                anchor_idx = j;
                min_x = p_min_x;
                max_x = p_max_x;
                min_y = p_min_y;
                max_y = p_max_y;
            } else {
                min_x = std::min(min_x, p_min_x);
                max_x = std::max(max_x, p_max_x);
                min_y = std::min(min_y, p_min_y);
                max_y = std::max(max_y, p_max_y);
                if (!pmeta.is_composed_child) {
                    anchor_idx = j;
                } else if (in.sprite_meta[anchor_idx].is_composed_child &&
                           p_max_y > std::max(in.projected[anchor_idx].bl.y, in.projected[anchor_idx].br.y)) {
                    anchor_idx = j;
                }
            }
            if (!pmeta.is_composed_child) {
                has_body = true;
                body_min_x = p_min_x;
                body_max_x = p_max_x;
            }
            max_caster_alpha = std::max(max_caster_alpha, std::clamp(pmeta.tint_alpha, 0.0f, 1.0f));
        }
        if (!has_caster || max_caster_alpha <= kMinCasterAlpha) continue;

        const ProjectedSprite& sp = in.projected[anchor_idx];
        const ProjectedSpriteMeta& sp_meta = in.sprite_meta[anchor_idx];
        const contract::DrawMeta* meta = FindSpriteDrawMeta(sp_meta, in.total_sprites, in.draw_meta);
        const bool grounded = IsGroundedActorMeta(meta);
        if (!grounded && (!scene.project_sprite_shadows || meta == nullptr || meta->render_class != kActorClass))
            continue;

        const f32 width_px = std::abs(max_x - min_x) * view_w;
        const f32 height_px = std::abs(max_y - min_y) * view_h;
        const f32 body_width_px = has_body ? (std::abs(body_max_x - body_min_x) * view_w) : width_px;
        const f32 contact_width_px = std::min(width_px, body_width_px * kMaxContactWidthToBodyRatio);
        const f32 size_fade =
            SmoothstepF(kMinSpritePx, kMinSpritePx * kMinSpriteRampMult, std::min(width_px, height_px));
        if (size_fade <= kShadowMinOpacityScale) continue;

        Vec2 foot_px{0.5f * (sp.bl.x + sp.br.x) * view_w, std::max(sp.bl.y, sp.br.y) * view_h};
        f32 shadow_depth = std::clamp(sp.sort_depth - kShadowDepthBias, 0.0f, 1.0f);
        f32 altitude = 0.0f;

        if (sp_meta.world_space && meta != nullptr && std::isfinite(meta->support_y)) {
            const Vec3 ground_cam =
                WorldToCameraSpace(in.cam, Vec3{sp_meta.world_pos.x, meta->support_y, sp_meta.world_pos.z});
            Vec3 ground_ndc{};
            if (ProjectCameraSpacePoint(in.cam, ground_cam, ground_ndc)) {
                foot_px = Vec2{ground_ndc.x * view_w, ground_ndc.y * view_h};
                shadow_depth = std::clamp(ground_ndc.z - kShadowDepthBias, 0.0f, 1.0f);
            }
            altitude = std::max(0.0f, sp_meta.world_pos.y - meta->support_y);
        }

        const bool has_explicit_entity_id =
            meta != nullptr && meta->draw_id != 0u && meta->draw_id != sp_meta.texture_id;
        if (has_explicit_entity_id && scene.explicit_shadow_ids.contains(meta->draw_id)) continue;
        if (scene.project_sprite_shadows && sp.tex) {
            const u64 owner =
                has_explicit_entity_id ? meta->draw_id : kSpriteDrawIdTag | (static_cast<u64>(src_idx) + 1u);
            scene.sprite_shadows[src_idx] = {owner, foot_px.y / view_h, grounded && altitude <= 0.0f,
                                             sp_meta.world_space};
            continue;
        }
        const f32 dist_inside = std::min({foot_px.x, view_w - foot_px.x, foot_px.y, view_h - foot_px.y});
        const f32 edge_fade = SmoothstepF(-kShadowEdgeFadeMarginPx, kShadowEdgeFadeMarginPx, dist_inside);
        const f32 wing_alpha = anchor_idx < in.wing_alphas.size() ? in.wing_alphas[anchor_idx] : 1.0f;
        const f32 opacity_scale = max_caster_alpha * size_fade * edge_fade * wing_alpha * wing_alpha;
        if (opacity_scale <= kShadowMinOpacityScale) continue;

        // Key temporal smoothing by stable entity metadata or slot index rather than per-frame animated texture_id.
        const u64 entity_id = has_explicit_entity_id ? meta->draw_id : (static_cast<u64>(sp_meta.source_index) + 1u);
        EmitCharacterShadowQuads(scene,
                                 CharacterShadowQuadParams{
                                     .foot_px = foot_px,
                                     .radius_px = contact_width_px * kSpriteRadiusScale,
                                     .height_px = height_px,
                                     .opacity_scale = opacity_scale,
                                     .contact_y_aspect = kContactYAspect,
                                     .viewport = shadow_lighting.viewport,
                                     .depth = shadow_depth,
                                     .entity_id = entity_id,
                                     .dt_sec = in.dt_sec,
                                     .cast_radius_px = width_px * kSpriteRadiusScale,
                                     .altitude = altitude,
                                 },
                                 shadow_lighting);
    }
}

struct WingRevealPassInput {
    usize total_sprites = 0u;
    Span<const contract::DrawMeta> draw_meta{};
    bool has_cam = false;
    const WorldLightingState* lighting = nullptr;
    f32 dt_sec = 0.0f;
};

void ComputeWingRevealAlphas(Scene& scene, const WingRevealPassInput& in, MutSpan<f32> wing_alphas) noexcept {
    auto& projected = scene.projected_sprites;
    const auto& sprite_meta = scene.projected_sprite_meta;
    const f32 aspect = (in.lighting != nullptr && in.lighting->viewport.y > 0u)
                           ? (static_cast<f32>(in.lighting->viewport.x) / static_cast<f32>(in.lighting->viewport.y))
                           : kReferenceAspect;

    core::ScratchGuard scratch = core::AcquireScratch();
    const usize sprite_slots = std::max<usize>(1u, in.total_sprites);
    MutSpan<u8> visited = scratch.Arena().AllocSpanNoZero<u8>(sprite_slots);
    std::ranges::fill(visited, u8{0u});

    for (usize i = 0u; i < projected.size(); ++i) {
        const usize src_idx = sprite_meta[i].source_index;
        if (src_idx < visited.size()) {
            if (visited[src_idx] != 0u) continue;
            visited[src_idx] = 1u;
        }
        usize anchor_idx = i;
        for (usize j = i + 1u; j < projected.size(); ++j) {
            if (sprite_meta[j].source_index == src_idx && !sprite_meta[j].is_composed_child) {
                anchor_idx = j;
                break;
            }
        }
        const ProjectedSprite& anchor = projected[anchor_idx];
        const ProjectedSpriteMeta& anchor_meta = sprite_meta[anchor_idx];
        const contract::DrawMeta* meta = FindSpriteDrawMeta(anchor_meta, in.total_sprites, in.draw_meta);
        WingRevealResult res{};
        if (in.has_cam && anchor_meta.world_space && anchor.layer >= 2 && anchor.layer < kUiOverlayMinLayer) {
            const bool staged = meta != nullptr && (meta->flags & kFlagWidescreenStaged) != 0u;
            const f32 ndc_x = (anchor.bl.x + anchor.br.x) - 1.0f;
            u64 draw_id = anchor_meta.parent_entity_id != 0u ? anchor_meta.parent_entity_id
                                                             : (static_cast<u64>(anchor_meta.source_index) + 1u);
            if (meta != nullptr) {
                draw_id = meta->draw_id;
            }
            res = scene.wing_reveal.Evaluate(draw_id, ndc_x, aspect, staged, in.dt_sec);
        }
        for (usize j = i; j < projected.size(); ++j) {
            if (sprite_meta[j].source_index != src_idx) continue;
            projected[j].color.x *= res.rgb_scale;
            projected[j].color.y *= res.rgb_scale;
            projected[j].color.z *= res.rgb_scale;
            projected[j].color.w *= res.alpha;
            if (j < wing_alphas.size()) wing_alphas[j] = res.alpha;
        }
    }
}

void EmitSortedProjectedSprites(Scene& scene, Span<const ProjectedSprite> projected, core::ScratchGuard& scratch) {
    scene.vertices.reserve(scene.vertices.size() + projected.size() * kQuadIndexCount);
    if (projected.size() == 1u) {
        EmitProjectedSprite(scene, projected.front());
        return;
    }
    MutSpan<SpriteSortKey> keys = scratch.Arena().AllocSpanNoZero<SpriteSortKey>(projected.size());
    if (keys.size() != projected.size()) {
        for (const auto& sp : projected) EmitProjectedSprite(scene, sp);
        return;
    }
    for (usize i = 0u; i < projected.size(); ++i) {
        keys[i] = SpriteSortKey{projected[i].layer, projected[i].sort_depth, static_cast<u32>(i)};
    }
    std::ranges::sort(keys, [](const SpriteSortKey& a, const SpriteSortKey& b) noexcept {
        if (a.layer != b.layer) return a.layer < b.layer;
        if (a.sort_depth != b.sort_depth) return a.sort_depth > b.sort_depth;
        return a.index < b.index;
    });
    for (const auto& key : keys) EmitProjectedSprite(scene, projected[key.index]);
}

[[nodiscard]] sim::BlendMode ParseLayerBlendMode(StrView mode, sim::BlendMode fallback) noexcept {
    if (mode == "additive") return sim::BlendMode::Additive;
    if (mode == "subtractive") return sim::BlendMode::Subtractive;
    if (mode == "quarter_additive") return sim::BlendMode::QuarterAdditive;
    if (mode == "alpha") return sim::BlendMode::Alpha;
    return fallback;
}

[[nodiscard]] modding::SpriteJointBox DeriveSpriteJointBox(const sim::SceneSprite& sprite, UVec2 tex_size) noexcept {
    if (sprite.joint_size > 0u) {
        return modding::SpriteJointBox{sprite.joint_u, sprite.joint_v, sprite.joint_size};
    }
    const f32 tw = static_cast<f32>(std::max(1u, tex_size.x));
    const f32 th = static_cast<f32>(std::max(1u, tex_size.y));
    const auto clamp_u16 = [](f32 v) noexcept -> u16 {
        return static_cast<u16>(std::clamp(std::lround(v), 0L, static_cast<long>(std::numeric_limits<u16>::max())));
    };
    const u16 u = clamp_u16(sprite.uv_min.x * tw);
    const u16 v = clamp_u16(sprite.uv_min.y * th);
    const f32 span =
        std::max(std::abs(sprite.uv_max.x - sprite.uv_min.x) * tw, std::abs(sprite.uv_max.y - sprite.uv_min.y) * th);
    return modding::SpriteJointBox{u, v, clamp_u16(span)};
}

[[nodiscard]] Vec2 ResolveParentPixelSize(const sim::SceneSprite& parent, bool has_tex,
                                          UVec2 parent_tex_size) noexcept {
    if (has_tex) {
        return Vec2{
            std::max(1.0f,
                     std::abs(parent.uv_max.x - parent.uv_min.x) * static_cast<f32>(std::max(1u, parent_tex_size.x))),
            std::max(1.0f,
                     std::abs(parent.uv_max.y - parent.uv_min.y) * static_cast<f32>(std::max(1u, parent_tex_size.y))),
        };
    }
    if (parent.joint_size > 0u) {
        const f32 dim = static_cast<f32>(parent.joint_size);
        return Vec2{dim, dim};
    }
    return Vec2{1.0f, 1.0f};
}

[[nodiscard]] sim::SceneSprite
BuildComposedLayerSprite(const sim::SceneSprite& parent, Vec2 parent_px, const CameraBasis& cam, bool has_cam,
                         const modding::SpriteCompositionLayer& layer,
                         const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures) noexcept {
    sim::SceneSprite out = parent;
    const f32 parent_px_w = std::max(1.0f, parent_px.x);
    const f32 parent_px_h = std::max(1.0f, parent_px.y);
    const f32 scale_unit_x = parent.size.x / parent_px_w;
    const f32 scale_unit_y = parent.size.y / parent_px_h;
    const f32 tile_w = layer.tile != nullptr ? static_cast<f32>(layer.tile->w) : parent_px_w;
    const f32 tile_h = layer.tile != nullptr ? static_cast<f32>(layer.tile->h) : parent_px_h;

    out.size = Vec2{tile_w * scale_unit_x * layer.scale_x, tile_h * scale_unit_y * layer.scale_y};
    // Place child in parent-local camera-aligned canvas space (top-left origin) so yaw/pitch never opens seams.
    const f32 delta_right = -parent.pivot.x * parent.size.x + layer.stitched_x * scale_unit_x;
    if (parent.world_space && has_cam) {
        const f32 delta_up = parent.pivot.y * parent.size.y - layer.stitched_y * scale_unit_y;
        out.position = parent.position + cam.right * delta_right + cam.up * delta_up;
    } else {
        const f32 delta_down = -parent.pivot.y * parent.size.y + layer.stitched_y * scale_unit_y;
        out.position = Vec3{parent.position.x + delta_right, parent.position.y + delta_down, parent.position.z};
    }
    out.pivot = Vec2{0.0f, 0.0f};
    out.mirror = layer.flip_x;
    out.uv_min = Vec2{layer.uv_min_x, layer.flip_y ? layer.uv_max_y : layer.uv_min_y};
    out.uv_max = Vec2{layer.uv_max_x, layer.flip_y ? layer.uv_min_y : layer.uv_max_y};
    out.color.w *= std::clamp(layer.alpha, 0.0f, 1.0f);
    if (!layer.material.inherit_palette) {
        out.palette_id = 0u;
    }
    if (layer.tile != nullptr) {
        out.blend = ParseLayerBlendMode(layer.tile->blend_mode, parent.blend);
    }
    if (layer.layer_order == modding::SpriteLayerOrder::Overlay) {
        out.layer = parent.layer + 1u;
    }
    if (!layer.active_file.empty()) {
        const u64 file_tex_id =
            core::Fnv1a64(std::as_bytes(std::span{layer.active_file.data(), layer.active_file.size()}));
        if (world_textures.contains(file_tex_id)) {
            out.texture_id = file_tex_id;
        }
    }
    return out;
}

void AppendWorldSprites(Scene& scene, Span<const sim::SceneSprite> sprites, Span<const contract::DrawMeta> draw_meta,
                        const CameraBasis& cam, bool has_cam,
                        const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures,
                        const WorldLightingState* lighting, f32 dt_sec, const SpriteCompositionContext* sprite_comp) {
    auto& projected = scene.projected_sprites;
    auto& sprite_meta = scene.projected_sprite_meta;
    projected.clear();
    sprite_meta.clear();
    if (projected.capacity() < sprites.size()) {
        projected.reserve(sprites.size());
        sprite_meta.reserve(sprites.size());
    }

    const bool resolve_extensions =
        sprite_comp != nullptr && sprite_comp->registry != nullptr && sprite_comp->registry->PackCount() > 0u;
    std::vector<modding::SpriteJointBox> present_joints;
    if (resolve_extensions) {
        present_joints.reserve(sprites.size());
        for (const auto& sp : sprites) {
            UVec2 ts{1u, 1u};
            (void)LookupWorldTexture(world_textures, sp.texture_id, &ts);
            present_joints.push_back(DeriveSpriteJointBox(sp, ts));
        }
    }

    const auto push_projected = [&](const sim::SceneSprite& sp, Vec3 anchor_world_pos, u64 anchor_texture_id,
                                    usize src_idx, f32 depth_bias, u64 parent_entity_id, bool is_composed_child,
                                    bool parent_suppressed, bool inherit_shadow) {
        ProjectedSprite item{};
        if (ProjectSprite(sp, cam, has_cam, world_textures, item)) {
            item.sort_depth = std::clamp(item.sort_depth + depth_bias, 0.0f, 1.0f);
            projected.push_back(item);
            sprite_meta.push_back(ProjectedSpriteMeta{
                .world_pos = anchor_world_pos,
                .texture_id = anchor_texture_id,
                .parent_entity_id = parent_entity_id,
                .source_index = src_idx,
                .tint_alpha = sp.color.w,
                .world_space = sp.world_space,
                .is_composed_child = is_composed_child,
                .parent_suppressed = parent_suppressed,
                .inherit_shadow = inherit_shadow,
            });
        }
    };

    for (usize idx = 0u; idx < sprites.size(); ++idx) {
        const auto& sprite = sprites[idx];
        const u64 parent_entity_id = sprite.texture_id;
        if (!resolve_extensions) {
            push_projected(sprite, sprite.position, sprite.texture_id, idx, 0.0f, parent_entity_id, false, false, true);
            continue;
        }
        UVec2 parent_ts{1u, 1u};
        const bool has_parent_tex =
            static_cast<bool>(LookupWorldTexture(world_textures, sprite.texture_id, &parent_ts));
        const Vec2 parent_px = ResolveParentPixelSize(sprite, has_parent_tex, parent_ts);
        const bool eff_flip_x = sprite.mirror != (sprite.uv_min.x > sprite.uv_max.x);
        const bool eff_flip_y = (sprite.uv_min.y > sprite.uv_max.y);
        const modding::SpriteCompositionInput comp_in{
            .area_id = sprite.area_id != 0u ? sprite.area_id : sprite_comp->area_id,
            .parent_joint = present_joints[idx],
            .present_joints = Span<const modding::SpriteJointBox>{present_joints},
            .parent_width = parent_px.x,
            .parent_height = parent_px.y,
            .parent_flip_x = eff_flip_x,
            .parent_flip_y = eff_flip_y,
            .anim_time_sec = sprite_comp->anim_time_sec,
            .high_res = true,
        };
        const modding::SpriteCompositionResult comp =
            sprite_comp->script_hook != nullptr
                ? sprite_comp->registry->ResolveComposition(comp_in, *sprite_comp->script_hook)
                : sprite_comp->registry->ResolveComposition(comp_in);

        constexpr f32 kBehindDepthBias = 1e-4f;
        constexpr f32 kFrontDepthBias = -1e-4f;
        constexpr f32 kMinSideDepthBias = 1e-5f;
        constexpr f32 kZBiasDepthScale = 5e-6f;
        constexpr f32 kMaxZBiasClamp = 10.0f;
        for (const auto& layer : comp.layers) {
            if (layer.layer_order != modding::SpriteLayerOrder::Behind) continue;
            const f32 z_delta = std::clamp(layer.z_bias, -kMaxZBiasClamp, kMaxZBiasClamp) * kZBiasDepthScale;
            const f32 depth_bias = std::max(kMinSideDepthBias, kBehindDepthBias - z_delta);
            push_projected(BuildComposedLayerSprite(sprite, parent_px, cam, has_cam, layer, world_textures),
                           sprite.position, sprite.texture_id, idx, depth_bias, parent_entity_id, true,
                           comp.suppress_parent, layer.material.inherit_shadow);
        }
        if (!comp.suppress_parent) {
            push_projected(sprite, sprite.position, sprite.texture_id, idx, 0.0f, parent_entity_id, false, false, true);
        }
        for (const auto& layer : comp.layers) {
            if (layer.layer_order == modding::SpriteLayerOrder::Behind) continue;
            const f32 z_delta = std::clamp(layer.z_bias, -kMaxZBiasClamp, kMaxZBiasClamp) * kZBiasDepthScale;
            const f32 depth_bias = std::min(-kMinSideDepthBias, kFrontDepthBias - z_delta);
            push_projected(BuildComposedLayerSprite(sprite, parent_px, cam, has_cam, layer, world_textures),
                           sprite.position, sprite.texture_id, idx, depth_bias, parent_entity_id, true,
                           comp.suppress_parent, layer.material.inherit_shadow);
        }
    }
    if (projected.empty()) return;

    core::ScratchGuard scratch = core::AcquireScratch();
    MutSpan<f32> wing_alphas = scratch.Arena().AllocSpanNoZero<f32>(projected.size());
    ComputeWingRevealAlphas(scene, WingRevealPassInput{sprites.size(), draw_meta, has_cam, lighting, dt_sec},
                            wing_alphas);

    if (has_cam && lighting != nullptr && lighting->shadows_enabled) {
        if (scene.project_sprite_shadows) scene.sprite_shadows.assign(sprites.size(), {});
        EmitSpriteWorldShadows(
            scene,
            SpriteWorldShadowInput{
                .projected = projected,
                .sprite_meta = sprite_meta,
                .wing_alphas = Span<const f32>{wing_alphas.data(), std::min(wing_alphas.size(), projected.size())},
                .total_sprites = sprites.size(),
                .draw_meta = draw_meta,
                .cam = cam,
                .lighting = *lighting,
                .dt_sec = dt_sec,
            });
    }
    EmitSortedProjectedSprites(scene, projected, scratch);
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
        out[i] = Vertex{src.position, src.uv, ApplyBlendColor(src.color, mesh.blend), src.normal};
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
    constexpr usize kRgbaBytesPerPixel = 4u;
    usize valid_count = 0u;
    for (const auto& src : uploads) {
        if (src.id == 0u || src.width == 0u || src.height == 0u) continue;
        const usize expected = static_cast<usize>(src.width) * src.height * kRgbaBytesPerPixel;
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
                                  const WorldLightingState* lighting, const SpriteCompositionContext* sprite_comp) {
    if (frame.camera.cut_epoch != scene.last_camera_cut_epoch) {
        scene.last_camera_cut_epoch = frame.camera.cut_epoch;
        scene.shadow_smoother.Reset();
        scene.wing_reveal.ResetForSceneCut();
        scene.has_last_world_cam = false;
        scene.last_camera_delta_norm = Vec2{0.0f};
    }
    if (has_cam) {
        if (scene.has_last_world_cam) {
            constexpr f32 kMinParallaxCamDist = 0.5f;
            const Vec3 delta_world = cam.target - scene.last_camera_target;
            const f32 dist = std::max(kMinParallaxCamDist, cam.distance);
            const f32 dx_cam = delta_world.x * cam.right.x + delta_world.y * cam.right.y + delta_world.z * cam.right.z;
            const f32 dy_cam = delta_world.x * cam.up.x + delta_world.y * cam.up.y + delta_world.z * cam.up.z;
            scene.last_camera_delta_norm = Vec2{
                (dx_cam / dist) * cam.half_focal_x,
                -(dy_cam / dist) * cam.half_focal_y,
            };
        } else {
            scene.last_camera_delta_norm = Vec2{0.0f};
        }
        scene.last_camera_target = cam.target;
        scene.has_last_world_cam = true;
    } else {
        scene.has_last_world_cam = false;
        scene.last_camera_delta_norm = Vec2{0.0f};
    }
    f32 dt_sec = 0.0f;
    if (lighting != nullptr) {
        if (lighting->anim_time_sec >= scene.last_anim_time_sec) {
            dt_sec = std::clamp(lighting->anim_time_sec - scene.last_anim_time_sec, 0.0f, kMaxFrameDtSec);
        }
        scene.last_anim_time_sec = lighting->anim_time_sec;
    }
    if (has_cam && !frame.world_meshes.empty()) {
        AppendWorldMeshes(scene, frame.world_meshes, cam, world_textures);
    }
    if (!frame.world_sprites.empty()) {
        AppendWorldSprites(scene, frame.world_sprites, frame.draw_meta, cam, has_cam, world_textures, lighting, dt_sec,
                           sprite_comp);
    }
}

void AppendWorldGeometry(Scene& scene, const sim::RenderFrameOutput& frame, UVec2 viewport,
                         const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures) {
    const bool has_cam = frame.camera.active;
    const CameraBasis cam = has_cam ? BuildCameraBasis(frame.camera, viewport) : CameraBasis{};
    AppendWorldGeometryWithBasis(scene, frame, cam, has_cam, world_textures, nullptr, nullptr);
}

} // namespace client::internal
