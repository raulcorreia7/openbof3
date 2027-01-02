#pragma once

// One-way boundary adapter converting legacy BOF3 fixed-point coordinates, GTE angles,
// and classic virtual framing into canonical RH Y-up world-meter engine camera descriptors.
// Strictly owned by games/bof3/ so generic engine/ remains 100% game-agnostic.

#include <engine/core/scalars.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sdk/contract.hpp>

namespace bof3::adapter {

using ::core::f32;
using ::core::i32;
using ::core::u32;
using ::core::u8;

inline constexpr f32 kFixed16ToMeters = 1.0f / 65536.0f;
inline constexpr f32 kFieldUnitsPerCell = 128.0f;
inline constexpr f32 kHeightUnitsToMeters = 0.5f / kFieldUnitsPerCell;
inline constexpr f32 kGteAnglesPerTurn = 4096.0f;
inline constexpr f32 kGteAnglesToRadians = (2.0f * std::numbers::pi_v<f32>) / kGteAnglesPerTurn;
inline constexpr u32 kClassicWidth = 320u;
inline constexpr u32 kClassicHeight = 240u;
inline constexpr f32 kClassicAspect = static_cast<f32>(kClassicWidth) / static_cast<f32>(kClassicHeight);
inline constexpr i32 kBaseDepthZ = 0x1194;
inline constexpr u32 kDefaultMaxWidescreenExtraCols = 368u;

[[nodiscard]] constexpr sdk::Float3 FieldFixedToMeters(i32 x_fixed, i32 z_height_units, i32 y_fixed) noexcept {
    return {
        static_cast<f32>(x_fixed) * kFixed16ToMeters,
        static_cast<f32>(z_height_units) * kHeightUnitsToMeters,
        static_cast<f32>(y_fixed) * kFixed16ToMeters,
    };
}

[[nodiscard]] constexpr sdk::Float3 GteAnglesToRadians(i32 vx, i32 vy, i32 vz) noexcept {
    return {
        static_cast<f32>(vx) * kGteAnglesToRadians,
        static_cast<f32>(vy) * kGteAnglesToRadians,
        static_cast<f32>(vz) * kGteAnglesToRadians,
    };
}

[[nodiscard]] inline f32 FocalLengthToVerticalFovRad(f32 focal_length) noexcept {
    constexpr f32 kDefaultFocal = 2.0f;
    const f32 safe_focal = focal_length > 1e-4f ? focal_length : kDefaultFocal;
    return 2.0f * std::atan(1.0f / safe_focal);
}

[[nodiscard]] inline f32 VerticalFovRadToFocalLength(f32 vfov_rad) noexcept {
    constexpr f32 kMinFov = 0.05f;
    constexpr f32 kMaxFov = 3.09f;
    const f32 clamped = std::clamp(vfov_rad, kMinFov, kMaxFov);
    return 1.0f / std::tan(0.5f * clamped);
}

[[nodiscard]] inline u32
ComputeClassicWidescreenExtraColumns(u32 drawable_w, u32 drawable_h,
                                     u32 max_extra_cols = kDefaultMaxWidescreenExtraCols) noexcept {
    if (drawable_w == 0u || drawable_h == 0u) return 0u;
    const f32 aspect = static_cast<f32>(drawable_w) / static_cast<f32>(drawable_h);
    if (aspect <= kClassicAspect + 1e-4f) return 0u;
    const f32 expanded_width = static_cast<f32>(kClassicHeight) * aspect;
    const f32 extra_each_side = 0.5f * std::max(0.0f, expanded_width - static_cast<f32>(kClassicWidth));
    const u32 cols = static_cast<u32>(std::floor(extra_each_side + 1e-4f));
    return std::min(cols, max_extra_cols);
}

[[nodiscard]] inline sdk::Quat4 OrthonormalBasisToQuat(sdk::Float3 right, sdk::Float3 up, sdk::Float3 back) noexcept {
    const f32 trace = right.x + up.y + back.z;
    sdk::Quat4 q{0.0f, 0.0f, 0.0f, 1.0f};
    if (trace > 0.0f) {
        const f32 s = std::sqrt(trace + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (up.z - back.y) / s;
        q.y = (back.x - right.z) / s;
        q.z = (right.y - up.x) / s;
    } else if (right.x > up.y && right.x > back.z) {
        const f32 s = std::sqrt(std::max(1e-8f, 1.0f + right.x - up.y - back.z)) * 2.0f;
        q.w = (up.z - back.y) / s;
        q.x = 0.25f * s;
        q.y = (up.x + right.y) / s;
        q.z = (back.x + right.z) / s;
    } else if (up.y > back.z) {
        const f32 s = std::sqrt(std::max(1e-8f, 1.0f + up.y - right.x - back.z)) * 2.0f;
        q.w = (back.x - right.z) / s;
        q.x = (up.x + right.y) / s;
        q.y = 0.25f * s;
        q.z = (back.y + up.z) / s;
    } else {
        const f32 s = std::sqrt(std::max(1e-8f, 1.0f + back.z - right.x - up.y)) * 2.0f;
        q.w = (right.y - up.x) / s;
        q.x = (back.x + right.z) / s;
        q.y = (back.y + up.z) / s;
        q.z = 0.25f * s;
    }
    const f32 norm = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (norm > 1e-6f) {
        const f32 inv = 1.0f / norm;
        q.x *= inv;
        q.y *= inv;
        q.z *= inv;
        q.w *= inv;
    }
    return q;
}

[[nodiscard]] inline sdk::WorldCamera BuildWorldCamera(const sdk::CameraView& legacy_cam,
                                                       bool infinite_reverse_z = true) noexcept {
    constexpr f32 kDefaultDistance = 12.0f;
    constexpr f32 kMinNear = 0.05f;
    constexpr f32 kQuatEps = 1e-4f;

    const f32 dist = legacy_cam.distance > 0.0f ? legacy_cam.distance : kDefaultDistance;
    const f32 near_m = std::max(kMinNear, legacy_cam.near_plane);
    const f32 far_m = std::max(near_m + 1.0f, legacy_cam.far_plane);

    sdk::Quat4 q = legacy_cam.rotation;
    const f32 norm_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    const bool has_angles = (legacy_cam.angles.x != 0.0f || legacy_cam.angles.y != 0.0f || legacy_cam.angles.z != 0.0f);
    const bool is_identity = (std::fabs(q.x) < kQuatEps && std::fabs(q.y) < kQuatEps && std::fabs(q.z) < kQuatEps &&
                              std::fabs(q.w - 1.0f) < kQuatEps);

    sdk::Float3 forward{0.0f, 0.0f, -1.0f};
    if (norm_sq > 1e-6f && std::fabs(norm_sq - 1.0f) < 0.1f && !(is_identity && has_angles)) {
        const f32 inv = 1.0f / std::sqrt(norm_sq);
        q.x *= inv;
        q.y *= inv;
        q.z *= inv;
        q.w *= inv;
        const f32 xx = q.x * q.x;
        const f32 yy = q.y * q.y;
        const f32 xz = q.x * q.z;
        const f32 yz = q.y * q.z;
        const f32 wx = q.w * q.x;
        const f32 wy = q.w * q.y;
        forward = {-(2.0f * (xz + wy)), -(2.0f * (yz - wx)), -(1.0f - 2.0f * (xx + yy))};
    } else {
        const f32 cp = std::cos(legacy_cam.angles.x);
        const f32 sp = std::sin(legacy_cam.angles.x);
        const f32 cy = std::cos(legacy_cam.angles.z);
        const f32 sy = std::sin(legacy_cam.angles.z);
        const sdk::Float3 eye_off{dist * cp * sy, dist * (-sp), dist * cp * cy};
        const f32 len =
            std::max(1e-4f, std::sqrt(eye_off.x * eye_off.x + eye_off.y * eye_off.y + eye_off.z * eye_off.z));
        forward = {-eye_off.x / len, -eye_off.y / len, -eye_off.z / len};
        sdk::Float3 right{-forward.z, 0.0f, forward.x};
        const f32 rlen = std::sqrt(right.x * right.x + right.y * right.y + right.z * right.z);
        if (rlen > 1e-4f) {
            right = {right.x / rlen, right.y / rlen, right.z / rlen};
        } else {
            right = {cy, 0.0f, -sy};
        }
        const sdk::Float3 up{
            right.y * forward.z - right.z * forward.y,
            right.z * forward.x - right.x * forward.z,
            right.x * forward.y - right.y * forward.x,
        };
        const sdk::Float3 back{-forward.x, -forward.y, -forward.z};
        q = OrthonormalBasisToQuat(right, up, back);
    }

    sdk::WorldCamera out{};
    out.abi_version = sdk::kContractABIVersion;
    out.struct_size = static_cast<u32>(sizeof(sdk::WorldCamera));
    out.position = {
        legacy_cam.target.x - forward.x * dist,
        legacy_cam.target.y - forward.y * dist,
        legacy_cam.target.z - forward.z * dist,
    };
    out.orientation = q;
    out.projection_kind = static_cast<u8>(infinite_reverse_z ? ENGINE_PROJECTION_PERSPECTIVE_INFINITE_REVERSE_Z
                                                             : ENGINE_PROJECTION_PERSPECTIVE_FINITE_REVERSE_Z);
    out.flags = static_cast<u8>(legacy_cam.allow_widescreen ? ENGINE_WORLD_CAMERA_FLAG_ALLOW_WIDESCREEN
                                                            : ENGINE_WORLD_CAMERA_FLAG_NONE);
    out.vfov_rad = FocalLengthToVerticalFovRad(legacy_cam.focal_length);
    out.near_m = near_m;
    out.far_m = far_m;
    out.aspect_override = 0.0f;
    out.jitter_ndc = {0.0f, 0.0f};
    out.cut_epoch = legacy_cam.cut_epoch;
    return out;
}

} // namespace bof3::adapter
