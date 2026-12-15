#pragma once

#include <bof3/ui_art.hpp>
#include <engine/core/types.hpp>

namespace bof3 {
using namespace engine::types;

struct ProjectedPoint {
    Vec2 screen{};
    f32 depth = 0.0f;
    f32 cam_z = 0.0f;
    bool visible = false;
};

// Retail PsyQ GTE field camera (SetGeomScreen(1000), default angle {-682, 0, 512}, base Z 4500).
struct FieldCamera {
    Vec3 target{0.0f, 0.0f, 0.0f};
    Vec3 angle_psx{-682.0f, 0.0f, 512.0f};
    Vec3 offset{0.0f, 0.0f, 0.0f};
    f32 base_z = 4500.0f;
    f32 geom_screen = 1000.0f;
    f32 near_z = 64.0f;
    f32 far_z = 32768.0f;

    Vec3 row0{1.0f, 0.0f, 0.0f};
    Vec3 row1{0.0f, 1.0f, 0.0f};
    Vec3 row2{0.0f, 0.0f, 1.0f};

    void rebuild_basis() noexcept;
    void turn_yaw(f32 delta_psx) noexcept;
    [[nodiscard]] ProjectedPoint project(Vec3 world_tile, const PsxCanvas& canvas) const noexcept;
};

} // namespace bof3
