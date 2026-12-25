#pragma once

#include <bof3/schema/ui_art.hpp>
#include <engine/core/math.hpp>

namespace bof3 {
using namespace core;

struct ProjectedPoint {
    Vec2 screen{};
    f32 depth = 0.0f;
    f32 cam_z = 0.0f;
    bool visible = false;
};

inline constexpr f32 kDefaultFieldCameraPitchRad = -math::kPi / 3.0f;
inline constexpr f32 kDefaultFieldCameraYawRad = math::kHalfPi * 0.5f;
inline constexpr f32 kDefaultFieldCameraBaseZ = 4500.0f;
inline constexpr f32 kDefaultFieldCameraGeomScreen = 1000.0f;
inline constexpr f32 kDefaultFieldCameraNearZ = 64.0f;
inline constexpr f32 kDefaultFieldCameraFarZ = 32768.0f;

// Field perspective camera parameterized in native radians and viewport space.
struct FieldCamera {
    Vec3 target{0.0f, 0.0f, 0.0f};
    Vec3 angles_rad{kDefaultFieldCameraPitchRad, 0.0f, kDefaultFieldCameraYawRad};
    Vec3 offset{0.0f, 0.0f, 0.0f};
    f32 base_z = kDefaultFieldCameraBaseZ;
    f32 geom_screen = kDefaultFieldCameraGeomScreen;
    f32 near_z = kDefaultFieldCameraNearZ;
    f32 far_z = kDefaultFieldCameraFarZ;

    Vec3 row0{1.0f, 0.0f, 0.0f};
    Vec3 row1{0.0f, 1.0f, 0.0f};
    Vec3 row2{0.0f, 0.0f, 1.0f};

    void RebuildBasis() noexcept;
    void TurnYaw(f32 delta_rad) noexcept;
    [[nodiscard]] ProjectedPoint Project(Vec3 world_tile, const ViewportCanvas& canvas) const noexcept;
};

} // namespace bof3
