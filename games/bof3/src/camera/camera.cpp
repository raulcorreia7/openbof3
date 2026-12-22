#include "camera/camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bof3 {

namespace {

constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
constexpr f32 kPsxFullCircleUnits = 4096.0f;
constexpr f32 kPsxAngleToRad = kTwoPi / kPsxFullCircleUnits;
constexpr f32 kTileToGte = 128.0f;
constexpr f32 kPsxScreenCenterXPx = 160.0f;
constexpr f32 kPsxScreenCenterYPx = 120.0f;
constexpr f32 kMinDepth = 0.0f;
constexpr f32 kMaxDepth = 1.0f;

} // namespace

void FieldCamera::rebuild_basis() noexcept {
    const f32 rx = angle_psx.x * kPsxAngleToRad;
    const f32 ry = angle_psx.y * kPsxAngleToRad;
    const f32 rz = angle_psx.z * kPsxAngleToRad;

    const f32 sx = std::sin(rx);
    const f32 cx = std::cos(rx);
    const f32 sy = std::sin(ry);
    const f32 cy = std::cos(ry);
    const f32 sz = std::sin(rz);
    const f32 cz = std::cos(rz);

    // PsyQ RotMatrix(vx, vy, vz) row-major matrix matching libgte.c.
    row0 = {cz * cy, -sz * cy, sy};
    row1 = {sz * cx + cz * sy * sx, cz * cx - sz * sy * sx, -cy * sx};
    row2 = {sz * sx - cz * sy * cx, cz * sx + sz * sy * cx, cy * cx};
}

void FieldCamera::turn_yaw(f32 delta_psx) noexcept {
    angle_psx.z = std::fmod(angle_psx.z + delta_psx, kPsxFullCircleUnits);
    if (angle_psx.z < 0.0f) angle_psx.z += kPsxFullCircleUnits;
    rebuild_basis();
}

ProjectedPoint FieldCamera::project(Vec3 world_tile, const PsxCanvas& canvas) const noexcept {
    const Vec3 local{
        (world_tile.x - target.x) * kTileToGte,
        (world_tile.z - target.z) * kTileToGte,
        -(world_tile.y - target.y) * kTileToGte,
    };

    const f32 cam_x = row0.x * local.x + row0.y * local.y + row0.z * local.z + offset.x;
    const f32 cam_y = row1.x * local.x + row1.y * local.y + row1.z * local.z + offset.y;
    const f32 cam_z = row2.x * local.x + row2.y * local.y + row2.z * local.z + offset.z + base_z;

    if (cam_z <= near_z) {
        return {{}, 0.0f, cam_z, false};
    }

    const f32 inv_z = geom_screen / cam_z;
    const f32 px = kPsxScreenCenterXPx + cam_x * inv_z;
    const f32 py = kPsxScreenCenterYPx + cam_y * inv_z;
    const f32 depth = std::clamp((cam_z - near_z) / (far_z - near_z), kMinDepth, kMaxDepth);

    return {
        {canvas.x(px), canvas.y(py)},
        depth,
        cam_z,
        true,
    };
}

} // namespace bof3
