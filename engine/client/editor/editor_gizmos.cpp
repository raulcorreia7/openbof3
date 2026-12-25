#include <engine/client/display_layout.hpp>
#include <engine/sim/components.hpp>

#include "editor_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace client::detail {
namespace {

constexpr f32 kReferenceAspect = 4.0f / 3.0f;
constexpr f32 kDefaultWorldDistance = 12.0f;
constexpr f32 kDefaultFocalScale = 1.6f;
constexpr f32 kMinCameraDepth = 0.05f;
constexpr f32 kDefaultFarPlane = 500.0f;
constexpr f32 kDepthRangeEpsilon = 1e-4f;
constexpr f32 kMinQuatNormSq = 1e-6f;
constexpr f32 kQuatNormTolerance = 0.1f;
constexpr f32 kLineHalfWidth = 0.0014f;
constexpr i32 kGridHalfExtent = 6;
constexpr f32 kAxisLength = 1.2f;
constexpr f32 kReticleRadius = 0.35f;
constexpr f32 kBoxHalfExtent = 0.45f;
constexpr f32 kBoxHeight = 1.4f;
constexpr f32 kMinActorHalfExtent = 0.35f;
constexpr f32 kMinActorHeight = 0.8f;

constexpr Vec4 kGridLineColor{0.34f, 0.46f, 0.60f, 0.42f};
constexpr Vec4 kGridAxisXColor{0.92f, 0.34f, 0.34f, 0.78f};
constexpr Vec4 kGridAxisZColor{0.34f, 0.62f, 0.96f, 0.78f};
constexpr Vec4 kAxisYColor{0.34f, 0.90f, 0.46f, 0.92f};
constexpr Vec4 kBoundsColor{0.98f, 0.80f, 0.26f, 0.90f};
constexpr Vec4 kReticleColor{0.32f, 0.92f, 0.96f, 0.90f};
constexpr Vec4 kWalkableColor{0.24f, 0.88f, 0.48f, 0.78f};
constexpr Vec4 kSlopeCellColor{0.96f, 0.72f, 0.22f, 0.82f};
constexpr Vec4 kBlockedCellColor{0.94f, 0.30f, 0.30f, 0.82f};
constexpr Vec4 kTriggerVolumeColor{0.88f, 0.34f, 0.96f, 0.88f};
constexpr usize kMaxWalkmeshWireTris = 192u;
constexpr usize kMaxTriggerBoxes = 8u;
constexpr usize kTriVerts = 3u;
constexpr f32 kWalkableNormalY = 0.7f;
constexpr f32 kSlopeNormalY = 0.3f;
constexpr f32 kTriggerHalfExtent = 0.85f;
constexpr f32 kTriggerHeight = 1.6f;

struct GizmoCameraBasis {
    Vec3 target{0.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 forward{0.0f, 0.0f, -1.0f};
    f32 distance = kDefaultWorldDistance;
    f32 focal_x = kDefaultFocalScale;
    f32 focal_y = kDefaultFocalScale * kReferenceAspect;
    f32 near_plane = kMinCameraDepth;
    f32 far_plane = kDefaultFarPlane;
    f32 aspect = kReferenceAspect;
};

[[nodiscard]] GizmoCameraBasis BuildGizmoBasis(const sim::SceneCamera& cam, u32 width, u32 height) noexcept {
    GizmoCameraBasis basis{};
    basis.target = cam.target;
    basis.distance = cam.distance > 0.0f ? cam.distance : kDefaultWorldDistance;
    basis.near_plane = std::max(kMinCameraDepth, cam.near_plane);
    basis.far_plane = std::max(basis.near_plane + 1.0f, cam.far_plane);
    basis.aspect = height > 0u ? static_cast<f32>(width) / static_cast<f32>(height) : kReferenceAspect;
    const f32 focal = cam.focal_length > 0.0f ? cam.focal_length : kDefaultFocalScale;
    const Vec2 focals = ResolveSceneCameraFocals(focal, basis.aspect, kReferenceAspect);
    basis.focal_x = focals.x;
    basis.focal_y = focals.y;

    const Vec4 q = cam.rotation;
    const f32 norm_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    const bool has_angles = (cam.angles.x != 0.0f || cam.angles.y != 0.0f || cam.angles.z != 0.0f);
    const bool is_identity_q = (std::abs(q.x) < kDepthRangeEpsilon && std::abs(q.y) < kDepthRangeEpsilon &&
                                std::abs(q.z) < kDepthRangeEpsilon && std::abs(q.w - 1.0f) < kDepthRangeEpsilon);
    if (norm_sq > kMinQuatNormSq && std::abs(norm_sq - 1.0f) < kQuatNormTolerance && !(is_identity_q && has_angles)) {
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
        return basis;
    }

    const f32 cp = std::cos(cam.angles.x);
    const f32 sp = std::sin(cam.angles.x);
    const f32 cy = std::cos(cam.angles.z);
    const f32 sy = std::sin(cam.angles.z);
    const Vec3 eye_offset{basis.distance * cp * sy, basis.distance * (-sp), basis.distance * cp * cy};
    const f32 len = std::max(kDepthRangeEpsilon, std::sqrt(eye_offset.x * eye_offset.x + eye_offset.y * eye_offset.y +
                                                           eye_offset.z * eye_offset.z));
    basis.forward = {-eye_offset.x / len, -eye_offset.y / len, -eye_offset.z / len};
    constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
    const Vec3 r{basis.forward.y * kWorldUp.z - basis.forward.z * kWorldUp.y,
                 basis.forward.z * kWorldUp.x - basis.forward.x * kWorldUp.z,
                 basis.forward.x * kWorldUp.y - basis.forward.y * kWorldUp.x};
    const f32 rlen = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
    basis.right = rlen > kDepthRangeEpsilon ? Vec3{r.x / rlen, r.y / rlen, r.z / rlen} : Vec3{cy, 0.0f, -sy};
    basis.up = {basis.right.y * basis.forward.z - basis.right.z * basis.forward.y,
                basis.right.z * basis.forward.x - basis.right.x * basis.forward.z,
                basis.right.x * basis.forward.y - basis.right.y * basis.forward.x};
    return basis;
}

[[nodiscard]] Vec3 WorldToCam(const GizmoCameraBasis& cam, Vec3 world_pos) noexcept {
    const Vec3 eye{cam.target.x - cam.forward.x * cam.distance, cam.target.y - cam.forward.y * cam.distance,
                   cam.target.z - cam.forward.z * cam.distance};
    const Vec3 d{world_pos.x - eye.x, world_pos.y - eye.y, world_pos.z - eye.z};
    return {d.x * cam.right.x + d.y * cam.right.y + d.z * cam.right.z, d.x * cam.up.x + d.y * cam.up.y + d.z * cam.up.z,
            d.x * cam.forward.x + d.y * cam.forward.y + d.z * cam.forward.z};
}

[[nodiscard]] bool ClipLineAndProject(const GizmoCameraBasis& cam, Vec3 wa, Vec3 wb, Vec2& out_a,
                                      Vec2& out_b) noexcept {
    Vec3 ca = WorldToCam(cam, wa);
    Vec3 cb = WorldToCam(cam, wb);
    if (ca.z < cam.near_plane && cb.z < cam.near_plane) return false;
    if (ca.z > cam.far_plane && cb.z > cam.far_plane) return false;
    if (ca.z < cam.near_plane) {
        const f32 dz = cb.z - ca.z;
        const f32 t = std::abs(dz) > kDepthRangeEpsilon ? (cam.near_plane - ca.z) / dz : 0.0f;
        ca = ca + (cb - ca) * t;
        ca.z = cam.near_plane;
    } else if (cb.z < cam.near_plane) {
        const f32 dz = ca.z - cb.z;
        const f32 t = std::abs(dz) > kDepthRangeEpsilon ? (cam.near_plane - cb.z) / dz : 0.0f;
        cb = cb + (ca - cb) * t;
        cb.z = cam.near_plane;
    }
    out_a = {0.5f + 0.5f * (ca.x / ca.z) * cam.focal_x, 0.5f - 0.5f * (ca.y / ca.z) * cam.focal_y};
    out_b = {0.5f + 0.5f * (cb.x / cb.z) * cam.focal_x, 0.5f - 0.5f * (cb.y / cb.z) * cam.focal_y};
    return true;
}

[[nodiscard]] bool ClipSegmentToRect(Vec2& a, Vec2& b, f32 rx, f32 ry, f32 rw, f32 rh) noexcept {
    const f32 dx = b.x - a.x;
    const f32 dy = b.y - a.y;
    f32 t0 = 0.0f;
    f32 t1 = 1.0f;
    const auto clip_edge = [&](f32 p, f32 q) noexcept {
        if (std::abs(p) <= kDepthRangeEpsilon) return q >= 0.0f;
        const f32 r = q / p;
        if (p < 0.0f) {
            if (r > t1) return false;
            t0 = std::max(t0, r);
        } else {
            if (r < t0) return false;
            t1 = std::min(t1, r);
        }
        return true;
    };
    if (!clip_edge(-dx, a.x - rx) || !clip_edge(dx, (rx + rw) - a.x) || !clip_edge(-dy, a.y - ry) ||
        !clip_edge(dy, (ry + rh) - a.y)) {
        return false;
    }
    const Vec2 orig_a = a;
    b = {orig_a.x + t1 * dx, orig_a.y + t1 * dy};
    a = {orig_a.x + t0 * dx, orig_a.y + t0 * dy};
    return true;
}

void EmitLine3D(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam, Vec3 wa, Vec3 wb, Vec4 rgba) {
    Vec2 pa{};
    Vec2 pb{};
    if (!ClipLineAndProject(cam, wa, wb, pa, pb)) return;
    const f32 pad_x = kLineHalfWidth / std::max(0.5f, cam.aspect);
    const f32 pad_y = kLineHalfWidth;
    if (!ClipSegmentToRect(pa, pb, kViewportX + pad_x, kViewportBodyY + pad_y, kViewportW - 2.0f * pad_x,
                           kViewportBodyH - 2.0f * pad_y)) {
        return;
    }
    const Vec2 dir = pb - pa;
    const f32 len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < kDepthRangeEpsilon) return;
    const Vec2 perp{(-dir.y / len) * pad_x, (dir.x / len) * pad_y};

    const auto push_tri = [&](Vec2 p0, Vec2 p1, Vec2 p2) {
        sim::RenderTriangle tri{};
        tri.a = p0;
        tri.b = p1;
        tri.c = p2;
        tri.rgba = rgba;
        tri.layer = kEditorGizmoLayer;
        tri.blend = sim::BlendMode::Alpha;
        frame.triangles.push_back(tri);
    };
    push_tri(pa - perp, pb - perp, pb + perp);
    push_tri(pa - perp, pb + perp, pa + perp);
}

void EmitGrid(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam) {
    const f32 base_x = std::floor(cam.target.x);
    const f32 base_z = std::floor(cam.target.z);
    const f32 y = cam.target.y;
    const f32 ext = static_cast<f32>(kGridHalfExtent);
    for (i32 i = -kGridHalfExtent; i <= kGridHalfExtent; ++i) {
        const f32 offset = static_cast<f32>(i);
        const Vec4 col_x = (i == 0) ? kGridAxisXColor : kGridLineColor;
        const Vec4 col_z = (i == 0) ? kGridAxisZColor : kGridLineColor;
        EmitLine3D(frame, cam, {base_x - ext, y, base_z + offset}, {base_x + ext, y, base_z + offset}, col_x);
        EmitLine3D(frame, cam, {base_x + offset, y, base_z - ext}, {base_x + offset, y, base_z + ext}, col_z);
    }
}

void EmitSelectionBounds(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam, Vec3 center,
                         f32 half_extent = kBoxHalfExtent, f32 height = kBoxHeight) {
    const Vec3 lo{center.x - half_extent, center.y, center.z - half_extent};
    const Vec3 hi{center.x + half_extent, center.y + height, center.z + half_extent};
    const std::array<Vec3, 8u> c{{
        {lo.x, lo.y, lo.z},
        {hi.x, lo.y, lo.z},
        {hi.x, lo.y, hi.z},
        {lo.x, lo.y, hi.z},
        {lo.x, hi.y, lo.z},
        {hi.x, hi.y, lo.z},
        {hi.x, hi.y, hi.z},
        {lo.x, hi.y, hi.z},
    }};
    constexpr usize kEdgeCount = 12u;
    constexpr std::array<std::pair<usize, usize>, kEdgeCount> kEdges{{
        {0u, 1u},
        {1u, 2u},
        {2u, 3u},
        {3u, 0u},
        {4u, 5u},
        {5u, 6u},
        {6u, 7u},
        {7u, 4u},
        {0u, 4u},
        {1u, 5u},
        {2u, 6u},
        {3u, 7u},
    }};
    for (const auto& [a, b] : kEdges) {
        EmitLine3D(frame, cam, c[a], c[b], kBoundsColor);
    }
    EmitLine3D(frame, cam, center, {center.x + kAxisLength, center.y, center.z}, kGridAxisXColor);
    EmitLine3D(frame, cam, center, {center.x, center.y + kAxisLength, center.z}, kAxisYColor);
    EmitLine3D(frame, cam, center, {center.x, center.y, center.z + kAxisLength}, kGridAxisZColor);
}

void EmitCameraReticle(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam) {
    const Vec3 t = cam.target;
    EmitLine3D(frame, cam, {t.x - kReticleRadius, t.y, t.z}, {t.x + kReticleRadius, t.y, t.z}, kReticleColor);
    EmitLine3D(frame, cam, {t.x, t.y, t.z - kReticleRadius}, {t.x, t.y, t.z + kReticleRadius}, kReticleColor);
    EmitLine3D(frame, cam, {t.x - kReticleRadius, t.y, t.z}, {t.x, t.y, t.z - kReticleRadius}, kReticleColor);
    EmitLine3D(frame, cam, {t.x, t.y, t.z - kReticleRadius}, {t.x + kReticleRadius, t.y, t.z}, kReticleColor);
    EmitLine3D(frame, cam, {t.x + kReticleRadius, t.y, t.z}, {t.x, t.y, t.z + kReticleRadius}, kReticleColor);
    EmitLine3D(frame, cam, {t.x, t.y, t.z + kReticleRadius}, {t.x - kReticleRadius, t.y, t.z}, kReticleColor);
}

void EmitWalkmeshTriangle(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam, const sim::SceneVertex& a,
                          const sim::SceneVertex& b, const sim::SceneVertex& c, usize& emitted) {
    const f32 ny = std::abs(a.normal.y + b.normal.y + c.normal.y) / 3.0f;
    Vec4 col = kBlockedCellColor;
    if (ny >= kWalkableNormalY) {
        col = kWalkableColor;
    } else if (ny >= kSlopeNormalY) {
        col = kSlopeCellColor;
    }
    EmitLine3D(frame, cam, a.position, b.position, col);
    EmitLine3D(frame, cam, b.position, c.position, col);
    EmitLine3D(frame, cam, c.position, a.position, col);
    ++emitted;
}

void EmitWalkmeshFallbackTiles(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam) {
    const f32 bx = std::floor(cam.target.x);
    const f32 bz = std::floor(cam.target.z);
    const f32 y = cam.target.y + 0.02f;
    for (i32 dz = -2; dz <= 2; ++dz) {
        for (i32 dx = -2; dx <= 2; ++dx) {
            const f32 x0 = bx + static_cast<f32>(dx);
            const f32 z0 = bz + static_cast<f32>(dz);
            const Vec4 col = (dx == -2 || dx == 2 || dz == -2 || dz == 2) ? kSlopeCellColor : kWalkableColor;
            EmitLine3D(frame, cam, {x0, y, z0}, {x0 + 1.0f, y, z0}, col);
            EmitLine3D(frame, cam, {x0 + 1.0f, y, z0}, {x0 + 1.0f, y, z0 + 1.0f}, col);
            EmitLine3D(frame, cam, {x0 + 1.0f, y, z0 + 1.0f}, {x0, y, z0 + 1.0f}, col);
            EmitLine3D(frame, cam, {x0, y, z0 + 1.0f}, {x0, y, z0}, col);
        }
    }
}

void EmitWalkmeshWireframe(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam) {
    usize emitted = 0u;
    for (const auto& mesh : frame.world_meshes) {
        if (emitted >= kMaxWalkmeshWireTris) break;
        if (!mesh.indices.empty()) {
            for (usize i = 0u; i + 2u < mesh.indices.size() && emitted < kMaxWalkmeshWireTris; i += kTriVerts) {
                const u32 i0 = mesh.indices[i];
                const u32 i1 = mesh.indices[i + 1u];
                const u32 i2 = mesh.indices[i + 2u];
                if (i0 < mesh.vertices.size() && i1 < mesh.vertices.size() && i2 < mesh.vertices.size()) {
                    EmitWalkmeshTriangle(frame, cam, mesh.vertices[i0], mesh.vertices[i1], mesh.vertices[i2], emitted);
                }
            }
        } else {
            for (usize i = 0u; i + 2u < mesh.vertices.size() && emitted < kMaxWalkmeshWireTris; i += kTriVerts) {
                EmitWalkmeshTriangle(frame, cam, mesh.vertices[i], mesh.vertices[i + 1u], mesh.vertices[i + 2u],
                                     emitted);
            }
        }
    }
    if (emitted == 0u) EmitWalkmeshFallbackTiles(frame, cam);
}

void EmitTriggerBox(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam, Vec3 center) {
    const Vec3 lo{center.x - kTriggerHalfExtent, center.y, center.z - kTriggerHalfExtent};
    const Vec3 hi{center.x + kTriggerHalfExtent, center.y + kTriggerHeight, center.z + kTriggerHalfExtent};
    const std::array<Vec3, 8u> c{{
        {lo.x, lo.y, lo.z},
        {hi.x, lo.y, lo.z},
        {hi.x, lo.y, hi.z},
        {lo.x, lo.y, hi.z},
        {lo.x, hi.y, lo.z},
        {hi.x, hi.y, lo.z},
        {hi.x, hi.y, hi.z},
        {lo.x, hi.y, hi.z},
    }};
    constexpr std::array<std::pair<usize, usize>, 12u> kEdges{{
        {0u, 1u},
        {1u, 2u},
        {2u, 3u},
        {3u, 0u},
        {4u, 5u},
        {5u, 6u},
        {6u, 7u},
        {7u, 4u},
        {0u, 4u},
        {1u, 5u},
        {2u, 6u},
        {3u, 7u},
    }};
    for (const auto& [a, b] : kEdges) {
        EmitLine3D(frame, cam, c[a], c[b], kTriggerVolumeColor);
    }
}

void EmitTriggerVolumes(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam) {
    const usize count = std::min(frame.world_sprites.size(), kMaxTriggerBoxes);
    for (usize i = 0u; i < count; ++i) {
        EmitTriggerBox(frame, cam, frame.world_sprites[i].position);
    }
    if (count == 0u) {
        EmitTriggerBox(frame, cam, cam.target);
    }
}

void EmitResolvedSelectionBounds(sim::RenderFrameOutput& frame, const GizmoCameraBasis& cam, u32 selected_entity,
                                 const sim::SimWorld* world) {
    Vec3 anchor = frame.position;
    f32 half_extent = kBoxHalfExtent;
    f32 box_height = kBoxHeight;
    bool resolved = false;
    if (world != nullptr) {
        const auto ent = static_cast<entt::entity>(selected_entity);
        if (world->Registry().valid(ent)) {
            if (const auto* tx = world->Registry().try_get<sim::Transform>(ent)) {
                anchor = tx->position;
                resolved = true;
            }
        }
    }
    if (!resolved && selected_entity < frame.world_sprites.size()) {
        const auto& sp = frame.world_sprites[selected_entity];
        anchor = sp.position;
        half_extent = std::max(kMinActorHalfExtent, std::abs(sp.size.x) * 0.5f);
        box_height = std::max(kMinActorHeight, std::abs(sp.size.y));
    }
    EmitSelectionBounds(frame, cam, anchor, half_extent, box_height);
}

[[nodiscard]] bool AnyGizmoEnabled(const EditorGizmoFlags& flags) noexcept {
    return flags.show_grid || flags.show_bounds || flags.show_camera_reticle || flags.show_walkmesh ||
           flags.show_triggers;
}

} // namespace

void DrawEditorGizmos(sim::RenderFrameOutput& frame, const EditorGizmoFlags& flags, u32 selected_entity,
                      const sim::SimWorld* world, u32 width, u32 height) {
    if (!frame.camera.active || !AnyGizmoEnabled(flags)) return;

    const GizmoCameraBasis cam = BuildGizmoBasis(frame.camera, width, height);
    if (flags.show_grid) EmitGrid(frame, cam);
    if (flags.show_walkmesh) EmitWalkmeshWireframe(frame, cam);
    if (flags.show_triggers) EmitTriggerVolumes(frame, cam);
    if (flags.show_bounds) EmitResolvedSelectionBounds(frame, cam, selected_entity, world);
    if (flags.show_camera_reticle) EmitCameraReticle(frame, cam);
}

} // namespace client::detail
