#pragma once

#include <bof3/domain/area/overlay_layout.hpp>

namespace bof3::area_overlay_ops {

inline void draw_spawn_slot(const PrimOps& ops, const u8* slot, u32 frame_count) noexcept {
    const u16 tpage = ops.get_tpage(kTpageDepth4Bit, kTpageAbrAdd, kFontTpageX, kFontTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 1, tpage, nullptr);
    ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizeDrMode));

    u16 size[2]{read_at<u16>(slot, kSpawnSlotRadiusOffset), 0u};
    u16 scale[2]{};
    Vec2i16 screen{};
    auto* pos_ptr = const_cast<u8*>(slot + kSpawnSlotPosOffset);
    ops.project_world_point(pos_ptr, size, scale);
    ops.camera_project_point(reinterpret_cast<i32*>(pos_ptr), &screen);

    const i16 radius = static_cast<i16>(static_cast<i32>(scale[0]) + static_cast<i32>(frame_count & 1u));
    const u8 core = slot[kSpawnSlotCoreShadeOffset];
    const u8 rim = slot[kSpawnSlotRimShadeOffset];
    u16 angle = 0u;
    do {
        u8* const prim = *ops.cursor;
        ops.set_poly_g3(prim);
        ops.set_semi_trans(prim, 1);
        const i16 x1 = static_cast<i16>(screen.x + fixed_mul_q12(radius, ops.rcos_fn(angle)));
        const i16 y1 = static_cast<i16>(screen.y + fixed_mul_q12(radius, ops.rsin_fn(angle)));
        angle = static_cast<u16>(angle + kFanAngleStep);
        const i16 x2 = static_cast<i16>(screen.x + fixed_mul_q12(radius, ops.rcos_fn(angle)));
        const i16 y2 = static_cast<i16>(screen.y + fixed_mul_q12(radius, ops.rsin_fn(angle)));
        write_xy(prim, kPolyG3X0Offset, screen.x, screen.y);
        write_xy(prim, kPolyG3X1Offset, x1, y1);
        write_xy(prim, kPolyG3X2Offset, x2, y2);
        write_rgb(prim, kPrimRgb0Offset, core, core, 0u);
        write_rgb(prim, kPolyG3R1Offset, rim, rim, 0u);
        write_rgb(prim, kPolyG3R2Offset, rim, rim, 0u);
        ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizePolyG3));
    } while (angle < kFullTurn);
}

inline void draw_color_fan(const PrimOps& ops, i32* pos, i16 origin, i32 flags, u32 frame_count) noexcept {
    const u16 tpage = ops.get_tpage(kTpageDepth4Bit, kTpageAbrAdd, kColorFanTpageX, kColorFanTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 1, tpage, nullptr);
    ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizeDrMode));

    u8 matrix[32]{};
    ops.camera_set_matrix(matrix);
    Vec2i16 screen{};
    ops.camera_project_point(pos, &screen);
    u16 size[2]{static_cast<u16>(origin), static_cast<u16>(origin)};
    u16 scale[2]{};
    ops.project_world_point(pos, size, scale);
    const i16 radius =
        static_cast<i16>(static_cast<i32>(static_cast<i16>(scale[0])) + static_cast<i32>(frame_count & 1u));
    Vec2i16 point{static_cast<i16>(screen.x + radius), screen.y};

    const u8 r0 = static_cast<u8>((flags & 4) << 5);
    const u8 g0 = static_cast<u8>((flags & 2) << 6);
    const u8 b0 = static_cast<u8>((flags & 1) << 7);
    i32 angle = 0;
    for (i32 i = 0; i < kFanSegments; ++i) {
        u8* const prim = *ops.cursor;
        ops.set_poly_g3(prim);
        ops.set_semi_trans(prim, 1);
        write_xy(prim, kPolyG3X0Offset, screen.x, screen.y);
        write_xy(prim, kPolyG3X1Offset, point.x, point.y);
        angle += static_cast<i32>(kFanAngleStep);
        const u16 wrapped = static_cast<u16>(angle);
        point.x = static_cast<i16>(screen.x + fixed_mul_q12(radius, ops.rcos_fn(wrapped)));
        point.y = static_cast<i16>(screen.y + fixed_mul_q12(radius, ops.rsin_fn(wrapped)));
        write_xy(prim, kPolyG3X2Offset, point.x, point.y);
        write_rgb(prim, kPrimRgb0Offset, r0, g0, b0);
        write_rgb(prim, kPolyG3R1Offset, 0u, 0u, 0u);
        write_rgb(prim, kPolyG3R2Offset, 0u, 0u, 0u);
        ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizePolyG3));
    }
}

} // namespace bof3::area_overlay_ops
