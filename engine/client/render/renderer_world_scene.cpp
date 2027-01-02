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

    f32 aspect = viewport.y > 0u ? static_cast<f32>(viewport.x) / static_cast<f32>(viewport.y) : kReferenceAspect;
    if (cam.aspect_override > 0.0f) aspect = cam.aspect_override;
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
        (cam.has_world_position || !(is_identity_q && has_angles))) {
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
        basis.eye = cam.has_world_position ? cam.position
                                           : Vec3{basis.target.x - basis.forward.x * basis.distance,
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

[[nodiscard]] usize ClipTriangleNearPlane(const std::array<ClipVertex, kTriangleVertexCount>& tri, f32 near_z,
                                          std::array<ClipVertex, kMaxNearClipVerts>& out) noexcept {
    usize out_count = 0u;
    for (usize i = 0u; i < kTriangleVertexCount; ++i) {
        const ClipVertex& prev = tri[(i + 2u) % kTriangleVertexCount];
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
                      const CameraBasis& cam, Vec2 uv_scale) {
    Vec3 pa{};
    Vec3 pb{};
    Vec3 pc{};
    if (!ProjectCameraSpacePoint(cam, va.cam_pos, pa) || !ProjectCameraSpacePoint(cam, vb.cam_pos, pb) ||
        !ProjectCameraSpacePoint(cam, vc.cam_pos, pc)) {
        return;
    }
    scene.vertices.push_back({pa, va.uv * uv_scale, va.color, va.normal});
    scene.vertices.push_back({pb, vb.uv * uv_scale, vb.color, vb.normal});
    scene.vertices.push_back({pc, vc.uv * uv_scale, vc.color, vc.normal});
}

void EmitTriangle(Scene& scene, const sim::SceneVertex& a, const sim::SceneVertex& b, const sim::SceneVertex& c,
                  const CameraBasis& cam, Vec2 uv_scale, sim::BlendMode blend) {
    const std::array<ClipVertex, kTriangleVertexCount> tri{{
        {WorldToCameraSpace(cam, a.position), a.uv, ApplyBlendColor(a.color, blend), a.normal},
        {WorldToCameraSpace(cam, b.position), b.uv, ApplyBlendColor(b.color, blend), b.normal},
        {WorldToCameraSpace(cam, c.position), c.uv, ApplyBlendColor(c.color, blend), c.normal},
    }};
    const bool all_beyond_far =
        tri[0].cam_pos.z > cam.far_plane && tri[1].cam_pos.z > cam.far_plane && tri[2].cam_pos.z > cam.far_plane;
    const bool all_behind_near =
        tri[0].cam_pos.z < cam.near_plane && tri[1].cam_pos.z < cam.near_plane && tri[2].cam_pos.z < cam.near_plane;
    if (all_beyond_far || all_behind_near) return;

    const bool all_in_front =
        tri[0].cam_pos.z >= cam.near_plane && tri[1].cam_pos.z >= cam.near_plane && tri[2].cam_pos.z >= cam.near_plane;
    if (all_in_front) {
        EmitProjectedTri(scene, tri[0], tri[1], tri[2], cam, uv_scale);
        return;
    }
    std::array<ClipVertex, kMaxNearClipVerts> clipped{};
    const usize count = ClipTriangleNearPlane(tri, cam.near_plane, clipped);
    for (usize i = 1u; i + 1u < count; ++i) {
        EmitProjectedTri(scene, clipped[0], clipped[i], clipped[i + 1u], cam, uv_scale);
    }
}

[[nodiscard]] bool ProjectSprite(const sim::SceneSprite& sprite, const CameraBasis& cam, bool has_cam,
                                 const ankerl::unordered_dense::map<u64, WorldTextureSlot>& textures,
                                 ProjectedSprite& out) noexcept {
    UVec2 tex_size{1u, 1u};
    const TextureHandle tex =
        LookupWorldTexture(textures, sprite.texture_id, &tex_size, {sprite.palette_id, sprite.palette_row});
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
        const TextureHandle tex =
            LookupWorldTexture(world_textures, mesh.texture_id, &tex_size, {mesh.palette_id, mesh.palette_row});
        const TextureHandle brightmap = LookupWorldTexture(world_textures, mesh.brightmap_id, nullptr);
        const Vec2 uv_scale = tex ? Vec2{static_cast<f32>(tex_size.x), static_cast<f32>(tex_size.y)} : Vec2{1.0f};
        const usize start = scene.vertices.size();
        ForEachMeshTriangle(mesh, [&](const auto& a, const auto& b, const auto& c) {
            EmitTriangle(scene, a, b, c, cam, uv_scale, mesh.blend);
        });
        const usize emitted = scene.vertices.size() - start;
        if (emitted == 0u) continue;
        scene.Begin(
            SceneBeginDesc{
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
                .source_world_mesh = mesh_idx,
            },
            emitted);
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

enum class SpriteContact : u8 { None, Grounded, Airborne };

[[nodiscard]] SpriteContact ResolveSpriteContact(const contract::DrawMeta* meta, bool projected) noexcept {
    if (meta == nullptr) return SpriteContact::Grounded;
    if (meta->render_class != kActorClass) return SpriteContact::None;
    if ((meta->flags & kFlagGrounded) != 0u || (meta->flags & kFlagNoBloom) == 0u) return SpriteContact::Grounded;
    return projected ? SpriteContact::Airborne : SpriteContact::None;
}

struct SpriteParts {
    MutSpan<ProjectedSprite> projected;
    Span<const ProjectedSpriteMeta> metadata;
    const contract::DrawMeta* draw;

    [[nodiscard]] bool OwnsWorldShadow() const noexcept {
        return metadata.front().world_space && draw && draw->render_class == kActorClass && draw->draw_id != 0u;
    }
};

struct SpriteCaster {
    usize anchor = 0u;
    f32 min_x = std::numeric_limits<f32>::max();
    f32 max_x = std::numeric_limits<f32>::lowest();
    f32 min_y = std::numeric_limits<f32>::max();
    f32 max_y = std::numeric_limits<f32>::lowest();
    f32 alpha = 0.0f;
};

// Attachments widen the directional cast. The parent anchors contact unless it was suppressed.
[[nodiscard]] SpriteCaster MeasureSpriteCaster(const SpriteParts& parts) noexcept {
    SpriteCaster caster{};
    for (usize i = 0u; i < parts.projected.size(); ++i) {
        const auto& meta = parts.metadata[i];
        const auto& part = parts.projected[i];
        if (part.layer < 2 || part.layer >= kUiOverlayMinLayer || part.blend != sim::BlendMode::Alpha) continue;
        if (!meta.inherit_shadow || meta.tint_alpha <= kMinCasterAlpha) continue;

        const auto& anchor = parts.projected[caster.anchor];
        const f32 bottom = std::max(part.tl.y, part.bl.y);
        if (caster.alpha == 0.0f || !meta.is_composed_child ||
            (parts.metadata[caster.anchor].is_composed_child && bottom > std::max(anchor.bl.y, anchor.br.y))) {
            caster.anchor = i;
        }
        caster.min_x = std::min({caster.min_x, part.bl.x, part.br.x});
        caster.max_x = std::max({caster.max_x, part.bl.x, part.br.x});
        caster.min_y = std::min({caster.min_y, part.tl.y, part.bl.y});
        caster.max_y = std::max(caster.max_y, bottom);
        caster.alpha = std::max(caster.alpha, std::clamp(meta.tint_alpha, 0.0f, 1.0f));
    }
    return caster;
}

struct SpriteFoot {
    Vec2 position;
    f32 depth;
    f32 altitude;
};

[[nodiscard]] SpriteFoot ProjectSpriteFoot(const SpriteParts& parts, usize anchor, const CameraBasis& cam,
                                           Vec2 view) noexcept {
    const auto& sp = parts.projected[anchor];
    const auto& sp_meta = parts.metadata[anchor];
    const auto* meta = parts.draw;
    Vec2 foot_px{0.5f * (sp.bl.x + sp.br.x) * view.x, std::max(sp.bl.y, sp.br.y) * view.y};
    f32 shadow_depth = sp.sort_depth;
    f32 altitude = 0.0f;

    if (sp_meta.world_space && meta != nullptr && std::isfinite(meta->support_y)) {
        const Vec3 ground_cam =
            WorldToCameraSpace(cam, Vec3{sp_meta.world_pos.x, meta->support_y, sp_meta.world_pos.z});
        Vec3 ground_ndc{};
        if (ProjectCameraSpacePoint(cam, ground_cam, ground_ndc)) {
            foot_px = Vec2{ground_ndc.x * view.x, ground_ndc.y * view.y};
            shadow_depth = ground_ndc.z;
        }
        altitude = std::max(0.0f, sp_meta.world_pos.y - meta->support_y);
    }

    return {foot_px, shadow_depth, altitude};
}

struct SpriteShadowView {
    const CameraBasis& cam;
    const WorldLightingState& lighting;
    f32 dt_sec;
};

void EmitSpriteWorldShadow(Scene& scene, const SpriteParts& parts, const SpriteShadowView& view, f32 wing_alpha) {
    const auto& lighting = view.lighting;
    constexpr f32 kContactYAspect = 0.42f;
    constexpr f32 kMinSpritePx = 4.0f;
    constexpr f32 kMinSpriteRampMult = 2.5f;
    constexpr f32 kSpriteRadiusScale = 0.45f;
    const f32 view_w = static_cast<f32>(std::max(1u, lighting.viewport.x));
    const f32 view_h = static_cast<f32>(std::max(1u, lighting.viewport.y));
    const auto contact = ResolveSpriteContact(parts.draw, scene.project_sprite_shadows);
    if (contact == SpriteContact::None) return;
    const auto caster = MeasureSpriteCaster(parts);
    if (caster.alpha <= kMinCasterAlpha) return;

    const auto& sp = parts.projected[caster.anchor];
    const auto& sp_meta = parts.metadata[caster.anchor];
    const usize src_idx = sp_meta.source_index;
    const auto* meta = parts.draw;
    const f32 width_px = (caster.max_x - caster.min_x) * view_w;
    const f32 height_px = (caster.max_y - caster.min_y) * view_h;
    const f32 body_width_px = !sp_meta.is_composed_child ? std::abs(sp.br.x - sp.bl.x) * view_w : width_px;
    const f32 contact_width_px = std::min(width_px, body_width_px * kMaxContactWidthToBodyRatio);
    const f32 size_fade = SmoothstepF(kMinSpritePx, kMinSpritePx * kMinSpriteRampMult, std::min(width_px, height_px));
    if (size_fade <= kShadowMinOpacityScale) return;

    const auto foot = ProjectSpriteFoot(parts, caster.anchor, view.cam, {view_w, view_h});
    const bool has_explicit_entity_id = meta != nullptr && meta->draw_id != 0u && meta->draw_id != sp_meta.texture_id;
    if (has_explicit_entity_id && scene.explicit_shadow_ids.contains(meta->draw_id)) return;
    if (scene.project_sprite_shadows && sp.tex) {
        const u64 owner = has_explicit_entity_id ? meta->draw_id : kSpriteDrawIdTag | (static_cast<u64>(src_idx) + 1u);
        scene.sprite_shadows[src_idx] = {
            owner,
            foot.position.y / view_h,
            contact == SpriteContact::Grounded && foot.altitude <= 0.0f,
            sp_meta.world_space,
            {foot.position.x / view_w, foot.depth},
        };
        return;
    }
    const f32 dist_inside =
        std::min({foot.position.x, view_w - foot.position.x, foot.position.y, view_h - foot.position.y});
    const f32 edge_fade = SmoothstepF(-kShadowEdgeFadeMarginPx, kShadowEdgeFadeMarginPx, dist_inside);
    const f32 opacity_scale = caster.alpha * size_fade * edge_fade * wing_alpha * wing_alpha;
    if (opacity_scale <= kShadowMinOpacityScale) return;

    // Key temporal smoothing by stable entity metadata or slot index rather than per-frame animated texture_id.
    const u64 entity_id = has_explicit_entity_id ? meta->draw_id : (static_cast<u64>(src_idx) + 1u);
    EmitCharacterShadowQuads(scene,
                             CharacterShadowQuadParams{
                                 .foot_px = foot.position,
                                 .radius_px = contact_width_px * kSpriteRadiusScale,
                                 .height_px = height_px,
                                 .opacity_scale = opacity_scale,
                                 .contact_y_aspect = kContactYAspect,
                                 .viewport = lighting.viewport,
                                 .depth = std::max(0.0f, foot.depth - kShadowDepthBias),
                                 .entity_id = entity_id,
                                 .dt_sec = view.dt_sec,
                                 .cast_radius_px = width_px * kSpriteRadiusScale,
                                 .altitude = foot.altitude,
                             },
                             lighting);
}

[[nodiscard]] f32 ApplyWingReveal(Scene& scene, const SpriteParts& parts, f32 aspect, f32 dt_sec) noexcept {
    const auto body = std::ranges::find(parts.metadata, false, &ProjectedSpriteMeta::is_composed_child);
    const usize anchor_idx = body == parts.metadata.end() ? 0u : static_cast<usize>(body - parts.metadata.begin());
    const auto& anchor = parts.projected[anchor_idx];
    const auto& anchor_meta = parts.metadata[anchor_idx];
    if (!anchor_meta.world_space || anchor.layer < 2 || anchor.layer >= kUiOverlayMinLayer) return 1.0f;

    const bool staged = parts.draw != nullptr && (parts.draw->flags & kFlagWidescreenStaged) != 0u;
    const f32 ndc_x = (anchor.bl.x + anchor.br.x) - 1.0f;
    const u64 parent = anchor_meta.parent_entity_id != 0u ? anchor_meta.parent_entity_id
                                                          : (static_cast<u64>(anchor_meta.source_index) + 1u);
    const u64 draw_id = parts.draw != nullptr ? parts.draw->draw_id : parent;
    const auto reveal = scene.wing_reveal.Evaluate(draw_id, ndc_x, aspect, staged, dt_sec);
    for (auto& part : parts.projected) {
        part.color.x *= reveal.rgb_scale;
        part.color.y *= reveal.rgb_scale;
        part.color.z *= reveal.rgb_scale;
        part.color.w *= reveal.alpha;
    }
    return reveal.alpha;
}

// World sprites own their silhouette and contact. Project only standalone capsules here.
void EmitWorldCapsules(Scene& scene, Span<const sim::ShadowCaster> casters, const SpriteShadowView& view) {
    const auto viewport = view.lighting.viewport;
    const auto& cam = view.cam;
    for (const auto& caster : casters) {
        if (!(caster.flags & ENGINE_SHADOW_CASTER_FLAG_WORLD_SPACE) || caster.radius <= 0.0f) continue;
        const auto id = caster.entity_id;
        if (id && (scene.explicit_shadow_ids.contains(id) || !scene.world_shadow_owners.insert(id).second)) continue;
        const auto pos = WorldToCameraSpace(cam, {caster.x, caster.y, caster.z});
        Vec3 ndc{};
        if (pos.z > cam.far_plane || !ProjectCameraSpacePoint(cam, pos, ndc)) continue;
        const auto scale = cam.half_focal_y * static_cast<f32>(viewport.y) / pos.z;
        const Vec2 foot{ndc.x * static_cast<f32>(viewport.x), ndc.y * static_cast<f32>(viewport.y)};
        const auto height = caster.height > 0.0f ? caster.height : 2.0f * caster.radius;
        EmitCharacterShadowQuads(scene,
                                 {
                                     .foot_px = foot,
                                     .radius_px = caster.radius * scale,
                                     .height_px = height * scale,
                                     .opacity_scale = caster.alpha,
                                     .viewport = viewport,
                                     .depth = std::clamp(ndc.z - kShadowDepthBias, 0.0f, 1.0f),
                                     .entity_id = id,
                                     .dt_sec = view.dt_sec,
                                     .grounded = (caster.flags & ENGINE_SHADOW_CASTER_FLAG_GROUNDED) != 0u,
                                 },
                                 view.lighting);
    }
}

// A billboard can extend below its world pivot. Intersect the lower corners' camera rays
// with the support plane so the floor cannot cut through a grounded actor's feet.
// Screen positions, UVs, the sorting anchor and the shadow caster remain unchanged.
void GroundBillboard(const SpriteParts& parts, const CameraBasis& cam) noexcept {
    const auto* meta = parts.draw;
    if (!meta || meta->render_class != kActorClass || !(meta->flags & kFlagGrounded) ||
        (meta->flags & contract::kDrawMetaFlagScreenSupport) || !parts.metadata.front().world_space)
        return;

    const f32 height = cam.eye.y - meta->support_y;
    if (!std::isfinite(height) || height <= kDepthRangeEpsilon) return;
    const auto ground = [&](Vec3& corner) {
        const f32 ray_y = cam.forward.y + cam.right.y * (corner.x - 0.5f) / cam.half_focal_x +
                          cam.up.y * (0.5f - corner.y) / cam.half_focal_y;
        const f32 depth = (1.0f + cam.near_plane * ray_y / height) * cam.inv_depth_span;
        if (depth > 0.0f && depth < corner.z) corner.z = std::nextafter(depth, 0.0f);
    };
    for (auto& sp : parts.projected) {
        if (!sp.depth_test || !sp.depth_write || sp.blend != sim::BlendMode::Alpha) continue;
        ground(sp.bl);
        ground(sp.br);
    }
}

void ApplySpriteLighting(Scene& scene, const sim::RenderFrameOutput& frame, const CameraBasis& cam,
                         const WorldLightingState* lighting, f32 dt_sec) {
    const f32 aspect = lighting != nullptr && lighting->viewport.y > 0u
                           ? static_cast<f32>(lighting->viewport.x) / static_cast<f32>(lighting->viewport.y)
                           : kReferenceAspect;
    Opt<WorldLightingState> anchored;
    const auto* shadows = lighting != nullptr && lighting->shadows_enabled ? lighting : nullptr;
    if (shadows != nullptr) {
        if (!shadows->camera_anchor.valid) {
            anchored.emplace(*shadows);
            anchored->camera_anchor = BuildWorldCameraAnchor(cam.target, cam.right, cam.forward, cam.distance,
                                                             cam.half_focal_x, cam.half_focal_y);
            shadows = &*anchored;
        }
        if (scene.project_sprite_shadows) scene.sprite_shadows.assign(frame.world_sprites.size(), {});
    }

    scene.world_shadow_owners.clear();
    scene.sprite_draws.Rebuild(frame.draw_meta, frame.world_sprites.size());

    // Projection emits contiguous parts for each source before the depth sort.
    const Span<const ProjectedSpriteMeta> metadata = scene.projected_sprite_meta;
    MutSpan<ProjectedSprite> projected = scene.projected_sprites;
    for (usize begin = 0u; begin < metadata.size();) {
        usize end = begin + 1u;
        while (end < metadata.size() && metadata[end].source_index == metadata[begin].source_index) ++end;
        const SpriteParts parts{projected.subspan(begin, end - begin), metadata.subspan(begin, end - begin),
                                scene.sprite_draws.Resolve(metadata[begin], frame.draw_meta)};
        // The host can lock native depth even when a module still submits HD lighting.
        if (!scene.vanilla_mode && frame.environment.hd_lighting) GroundBillboard(parts, cam);
        const f32 alpha = ApplyWingReveal(scene, parts, aspect, dt_sec);
        if (shadows != nullptr) {
            if (!frame.shadow_casters.empty() && parts.OwnsWorldShadow())
                scene.world_shadow_owners.insert(parts.draw->draw_id);
            EmitSpriteWorldShadow(scene, parts, {cam, *shadows, dt_sec}, alpha);
        }
        begin = end;
    }
    if (shadows) EmitWorldCapsules(scene, frame.shadow_casters, {cam, *shadows, dt_sec});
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

[[nodiscard]] f32 LayerDepthBias(const modding::SpriteExtensionTransform& layer) noexcept {
    constexpr f32 kBehindDepthBias = 1e-4f;
    constexpr f32 kFrontDepthBias = -1e-4f;
    constexpr f32 kMinSideDepthBias = 1e-5f;
    constexpr f32 kZBiasDepthScale = 5e-6f;
    constexpr f32 kMaxZBiasClamp = 10.0f;
    const f32 z_delta = std::clamp(layer.z_bias, -kMaxZBiasClamp, kMaxZBiasClamp) * kZBiasDepthScale;
    if (layer.tile->layer_order == modding::SpriteLayerOrder::Behind) {
        return std::max(kMinSideDepthBias, kBehindDepthBias - z_delta);
    }
    return std::min(-kMinSideDepthBias, kFrontDepthBias - z_delta);
}

struct SpriteProjection {
    Scene& scene;
    Span<const sim::SceneSprite> sprites;
    const CameraBasis& cam;
    bool has_cam;
    const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures;

    [[nodiscard]] sim::SceneSprite
    BuildComposedLayerSprite(const sim::SceneSprite& parent, const modding::SpriteCompositionInput& input,
                             const modding::SpriteExtensionTransform& layer) const noexcept;
    void ProjectPart(usize src_idx, const sim::SceneSprite& sp,
                     const modding::SpriteExtensionTransform* layer = nullptr, bool parent_suppressed = false) const;
    void ProjectComposition(usize idx, const SpriteCompositionContext& context) const;
    void ProjectSources(const SpriteCompositionContext* context) const;
};

sim::SceneSprite
SpriteProjection::BuildComposedLayerSprite(const sim::SceneSprite& parent, const modding::SpriteCompositionInput& input,
                                           const modding::SpriteExtensionTransform& layer) const noexcept {
    sim::SceneSprite out = parent;
    const auto& tile = *layer.tile;
    const auto placement = modding::PlaceSpriteLayer(input, layer);
    const f32 scale_unit_x = parent.size.x / std::max(1.0f, input.parent_width);
    const f32 scale_unit_y = parent.size.y / std::max(1.0f, input.parent_height);
    const f32 tile_w = static_cast<f32>(tile.w);
    const f32 tile_h = static_cast<f32>(tile.h);

    out.size = Vec2{tile_w * scale_unit_x * layer.scale_x, tile_h * scale_unit_y * layer.scale_y};
    // Place child in parent-local camera-aligned canvas space (top-left origin) so yaw/pitch never opens seams.
    const f32 delta_right = -parent.pivot.x * parent.size.x + placement.stitched_x * scale_unit_x;
    if (parent.world_space && has_cam) {
        const f32 delta_up = parent.pivot.y * parent.size.y - placement.stitched_y * scale_unit_y;
        out.position = parent.position + cam.right * delta_right + cam.up * delta_up;
    } else {
        const f32 delta_down = -parent.pivot.y * parent.size.y + placement.stitched_y * scale_unit_y;
        out.position = Vec3{parent.position.x + delta_right, parent.position.y + delta_down, parent.position.z};
    }
    out.pivot = Vec2{0.0f, 0.0f};
    out.mirror = placement.flip_x;
    out.uv_min = Vec2{placement.uv_min_x, placement.flip_y ? placement.uv_max_y : placement.uv_min_y};
    out.uv_max = Vec2{placement.uv_max_x, placement.flip_y ? placement.uv_min_y : placement.uv_max_y};
    out.color.w *= std::clamp(layer.alpha, 0.0f, 1.0f);
    if (!tile.material.inherit_palette) out.palette_id = 0u;
    out.blend = ParseLayerBlendMode(tile.blend_mode, parent.blend);
    if (tile.layer_order == modding::SpriteLayerOrder::Overlay) out.layer = parent.layer + 1u;
    if (!placement.active_file.empty()) {
        const u64 file_tex_id = tile.TextureId(placement.active_file);
        if (world_textures.contains(file_tex_id)) {
            out.texture_id = file_tex_id;
        }
    }
    return out;
}

void SpriteProjection::ProjectPart(usize src_idx, const sim::SceneSprite& sp,
                                   const modding::SpriteExtensionTransform* layer, bool parent_suppressed) const {
    ProjectedSprite item{};
    if (!ProjectSprite(sp, cam, has_cam, world_textures, item)) return;
    const auto& parent = sprites[src_idx];
    const auto* tile = layer != nullptr ? layer->tile : nullptr;
    const f32 bias = layer != nullptr ? LayerDepthBias(*layer) : 0.0f;
    item.sort_depth = std::clamp(item.sort_depth + bias, 0.0f, 1.0f);
    scene.projected_sprites.push_back(item);
    scene.projected_sprite_meta.push_back(ProjectedSpriteMeta{
        .world_pos = parent.position,
        .texture_id = parent.texture_id,
        .parent_entity_id = parent.texture_id,
        .source_index = src_idx,
        .tint_alpha = sp.color.w,
        .world_space = sp.world_space,
        .is_composed_child = tile != nullptr,
        .parent_suppressed = parent_suppressed,
        .inherit_shadow = tile == nullptr || tile->material.inherit_shadow,
        .extension = tile,
    });
}

void SpriteProjection::ProjectComposition(usize idx, const SpriteCompositionContext& context) const {
    const auto& sprite = sprites[idx];
    UVec2 parent_ts{1u, 1u};
    const bool has_parent_tex = static_cast<bool>(
        LookupWorldTexture(world_textures, sprite.texture_id, &parent_ts, {sprite.palette_id, sprite.palette_row}));
    const Vec2 parent_px = ResolveParentPixelSize(sprite, has_parent_tex, parent_ts);
    const modding::SpriteCompositionInput input{
        .area_id = sprite.area_id != 0u ? sprite.area_id : context.area_id,
        .parent_joint = scene.sprite_joints[idx],
        .present_joints = scene.sprite_joints,
        .parent_width = parent_px.x,
        .parent_height = parent_px.y,
        .parent_flip_x = sprite.mirror != (sprite.uv_min.x > sprite.uv_max.x),
        .parent_flip_y = sprite.uv_min.y > sprite.uv_max.y,
        .anim_time_sec = context.anim_time_sec,
        .high_res = true,
    };
    auto& comp = scene.sprite_composition;
    if (context.script_hook != nullptr) {
        context.registry->PlanComposition(input, comp, *context.script_hook);
    } else {
        context.registry->PlanComposition(input, comp);
    }

    // Registry layers are ordered behind, front, overlay. Insert the parent at the first front-facing layer.
    bool parent_pending = !comp.suppress_parent;
    for (const auto& layer : comp.transforms) {
        if (parent_pending && layer.tile->layer_order != modding::SpriteLayerOrder::Behind) {
            ProjectPart(idx, sprite);
            parent_pending = false;
        }
        ProjectPart(idx, BuildComposedLayerSprite(sprite, input, layer), &layer, comp.suppress_parent);
    }
    if (parent_pending) ProjectPart(idx, sprite);
}

void SpriteProjection::ProjectSources(const SpriteCompositionContext* context) const {
    scene.projected_sprites.clear();
    scene.projected_sprite_meta.clear();
    scene.projected_sprites.reserve(sprites.size());
    scene.projected_sprite_meta.reserve(sprites.size());
    if (context == nullptr || context->registry == nullptr || context->registry->PackCount() == 0u) {
        for (usize idx = 0u; idx < sprites.size(); ++idx) ProjectPart(idx, sprites[idx]);
        return;
    }

    scene.sprite_joints.clear();
    scene.sprite_joints.reserve(sprites.size());
    for (const auto& sp : sprites) {
        UVec2 ts{1u, 1u};
        (void)LookupWorldTexture(world_textures, sp.texture_id, &ts, {sp.palette_id, sp.palette_row});
        scene.sprite_joints.push_back(DeriveSpriteJointBox(sp, ts));
    }
    for (usize idx = 0u; idx < sprites.size(); ++idx) ProjectComposition(idx, *context);
    scene.sprite_composition.transforms.clear();
}

} // namespace

void SpriteDrawIndex::Rebuild(Span<const contract::DrawMeta> rows, usize source_count) {
    m_by_id.clear();
    m_positional.clear();
    for (usize i = 0u; i < rows.size(); ++i) {
        const auto& meta = rows[i];
        if (IsNonSpriteDrawMeta(meta)) continue;
        m_positional.push_back(i);
        const bool actor = meta.render_class == kActorClass;
        const u64 low = meta.draw_id & kDrawIdLow48Mask;
        auto& candidates = m_by_id[actor && low != 0u ? low : meta.draw_id];
        auto& slot = actor ? candidates.actor : candidates.exact;
        slot = std::min(slot, i);
        if (meta.draw_id < source_count && (actor || meta.render_class == kEffectClass)) {
            auto& source = m_by_id[meta.draw_id].source;
            source = std::min(source, i);
        }
    }
    if (m_positional.size() != source_count) m_positional.clear();
}

const SpriteDrawIndex::Candidates& SpriteDrawIndex::Lookup(u64 id) const noexcept {
    if (const auto it = m_by_id.find(id); it != m_by_id.end()) return it->second;
    static constexpr Candidates kEmpty{};
    return kEmpty;
}

usize SpriteDrawIndex::MatchTexture(u64 texture_id) const noexcept {
    // An actor with the same nonzero low bits outranks even an exact overlay match.
    const u64 low = texture_id & kDrawIdLow48Mask;
    const u64 actor_key = low != 0u ? low : texture_id;
    const auto& by_actor = Lookup(actor_key);
    if (low != 0u && by_actor.actor != Candidates::kMissing) return by_actor.actor;
    const auto& raw = actor_key == texture_id ? by_actor : Lookup(texture_id);
    const u64 tagged_id = kSpriteDrawIdTag | (texture_id & kDrawIdPayloadMask);
    const auto& tagged = tagged_id == texture_id ? raw : Lookup(tagged_id);
    const usize actor = std::min(raw.actor, tagged.actor);
    return actor != Candidates::kMissing ? actor : std::min(raw.exact, tagged.exact);
}

const contract::DrawMeta* SpriteDrawIndex::Resolve(const ProjectedSpriteMeta& sprite,
                                                   Span<const contract::DrawMeta> rows) const noexcept {
    if (m_by_id.empty()) return nullptr;
    if (sprite.texture_id != 0u) {
        const usize match = MatchTexture(sprite.texture_id);
        if (match < rows.size()) return &rows[match];
    }
    const usize source = sprite.source_index < m_positional.size() ? m_positional[sprite.source_index]
                                                                   : Lookup(sprite.source_index).source;
    return source < rows.size() ? &rows[source] : nullptr;
}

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

void AppendWorldGeometryWithBasis(Scene& scene, const sim::RenderFrameOutput& frame, const WorldCameraBasis& cam,
                                  bool has_cam,
                                  const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures,
                                  const WorldLightingState* lighting, const SpriteCompositionContext* sprite_comp) {
    if (frame.camera.cut_epoch != scene.last_camera_cut_epoch) {
        scene.last_camera_cut_epoch = frame.camera.cut_epoch;
        scene.shadow_smoother.Reset();
        scene.wing_reveal.ResetForSceneCut();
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
    if (frame.world_sprites.empty() && frame.shadow_casters.empty()) return;

    const SpriteProjection projection{scene, frame.world_sprites, cam, has_cam, world_textures};
    projection.ProjectSources(sprite_comp);
    if (has_cam) ApplySpriteLighting(scene, frame, cam, lighting, dt_sec);
    if (scene.projected_sprites.empty()) return;
    core::ScratchGuard scratch = core::AcquireScratch();
    EmitSortedProjectedSprites(scene, scene.projected_sprites, scratch);
}

void AppendWorldGeometry(Scene& scene, const sim::RenderFrameOutput& frame, UVec2 viewport,
                         const ankerl::unordered_dense::map<u64, WorldTextureSlot>& world_textures) {
    const bool has_cam = frame.camera.active;
    const CameraBasis cam = has_cam ? BuildCameraBasis(frame.camera, viewport) : CameraBasis{};
    AppendWorldGeometryWithBasis(scene, frame, cam, has_cam, world_textures, nullptr, nullptr);
}

} // namespace client::internal
