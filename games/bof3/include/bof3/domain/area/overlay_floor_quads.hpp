#pragma once

#include <bof3/domain/area/overlay_layout.hpp>

namespace bof3::area_overlay_ops {

inline void set_quad_axis(SVector* v, bool use_y, i16 value) noexcept {
    for (i32 k = 0; k < 4; ++k) {
        if (use_y) {
            v[k].y = value;
        } else {
            v[k].x = value;
        }
    }
}

inline void set_quad_pair_xy(SVector* v, bool use_y, i16 pair02, i16 pair13) noexcept {
    if (use_y) {
        v[0].y = pair02;
        v[2].y = pair02;
        v[1].y = pair13;
        v[3].y = pair13;
    } else {
        v[0].x = pair02;
        v[2].x = pair02;
        v[1].x = pair13;
        v[3].x = pair13;
    }
}

inline void project_and_apply_quad(const PrimOps& ops, SVector* v, u8* prim, u32 tile_word) noexcept {
    i32 depth = 0;
    i32 flag = 0;
    ops.rot_trans_pers4(&v[0], &v[1], &v[2], &v[3], reinterpret_cast<i32*>(prim + kPolyFt4X0Offset),
                        reinterpret_cast<i32*>(prim + kPolyFt4X1Offset),
                        reinterpret_cast<i32*>(prim + kPolyFt4X2Offset),
                        reinterpret_cast<i32*>(prim + kPolyFt4X3Offset), &depth, &flag);
    ops.apply_tile_to_quad(tile_word, prim, 1);
}

inline void draw_floor_quad(const PrimOps& ops, const u8* actor, SVector* scratch, u32 sprite_word) noexcept {
    const u16 tpage = make_tpage(kTpageDepth8Bit, kTpageAbrHalf, kFloorQuadTpageX, kFloorQuadTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 0, tpage, nullptr);
    ops.gfx_add_prim(kGfxLayerFieldScene, static_cast<i32>(kPrimSizeDrMode));

    u8* const prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    ops.set_shade_tex(prim, 0);

    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i32 px = coord_int(read_at<i32>(actor, kActorPosXOffset));
    const i32 py = coord_int(read_at<i32>(actor, kActorPosYOffset));
    const u16 sy = read_at<u16>(actor, kActorScreenYOffset);
    if (dir_nonzero) {
        set_quad_axis(scratch, true, static_cast<i16>(((py - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
        const i16 vx0 = static_cast<i16>(((px - 0x7F) << 7) - (static_cast<i32>(sy) - kFloorQuadHalfBias));
        const i16 vx1 =
            static_cast<i16>(((px - kFloorQuadCoordOrigin) << 7) - (static_cast<i32>(sy) + kFloorQuadHalfBias));
        set_quad_pair_xy(scratch, false, vx0, vx1);
    } else {
        set_quad_axis(scratch, false, static_cast<i16>(((px - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
        const i16 vy0 = static_cast<i16>(((py - 0x7F) << 7) + (static_cast<i32>(sy) + kFloorQuadHalfBias));
        const i16 vy1 =
            static_cast<i16>(((py - kFloorQuadCoordOrigin) << 7) + static_cast<i16>(sy - kFloorQuadHalfBias));
        set_quad_pair_xy(scratch, true, vy0, vy1);
    }

    const i32 x0 = (static_cast<i32>(scratch[0].x) + 0x4000) << 9;
    const i32 y0 = (static_cast<i32>(scratch[0].y) + 0x4000) << 9;
    scratch[0].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 + kFloorQuadHalfBias);
    scratch[2].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 + 0x180);
    const i32 x1 = (static_cast<i32>(scratch[1].x) + 0x4000) << 9;
    const i32 y1 = (static_cast<i32>(scratch[1].y) + 0x4000) << 9;
    scratch[1].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 + kFloorQuadHalfBias);
    scratch[3].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 + 0x180);

    project_and_apply_quad(ops, scratch, prim, sprite_word);
    ops.gfx_add_prim(kGfxLayerFieldScene, static_cast<i32>(kPrimSizePolyFt4));
}

inline void fill_pair_row_corners(const u8* actor, SVector* scratch, const u8* scale, i32 i) noexcept {
    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i16 sy = read_at<i16>(actor, kActorScreenYOffset);
    const i8 bias = static_cast<i8>(scale[i]);
    const i16 product = static_cast<i16>(sy * bias);
    const i16 off0 = static_cast<i16>(product + kFloorQuadHalfBias);
    const i16 off1 = static_cast<i16>(product - kFloorQuadHalfBias);
    if (dir_nonzero) {
        const i32 px = coord_int(read_at<i32>(actor, kActorPosXOffset));
        const i32 base = (px + (i - kFloorQuadCoordOrigin)) << 7;
        set_quad_pair_xy(scratch, false, static_cast<i16>(base - off0), static_cast<i16>(base - off1));
    } else {
        const i32 py = coord_int(read_at<i32>(actor, kActorPosYOffset));
        const i16 base = static_cast<i16>((py - (i + 0x7F)) << 7);
        set_quad_pair_xy(scratch, true, static_cast<i16>(base + off0), static_cast<i16>(base + off1));
    }
}

inline void update_terrain_pair(const PrimOps& ops, const u8* actor, SVector* scratch,
                                const TerrainPairParams& params) noexcept {
    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i32 pos_x = read_at<i32>(actor, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(actor, kActorPosYOffset);
    const u16 pos_z = static_cast<u16>(coord_int(read_at<i32>(actor, kActorPosZOffset)));
    if (dir_nonzero) {
        set_quad_axis(scratch, true,
                      static_cast<i16>(((coord_int(pos_y) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    } else {
        set_quad_axis(scratch, false,
                      static_cast<i16>(((coord_int(pos_x) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    }
    if (params.init_z_from_actor) {
        scratch[0].z = static_cast<i16>(pos_z - kArea168InitZOffset);
        scratch[1].z = scratch[0].z;
        scratch[2].z = static_cast<i16>(pos_z);
        scratch[3].z = scratch[2].z;
    }

    const u16 tpage = make_tpage(kTpageDepth8Bit, kTpageAbrHalf, kFloorQuadTpageX, kFloorQuadTpageY);
    const i32 gravity = read_at<i32>(actor, kActorGravityOffset);
    for (i32 i = 0; i < 2; ++i) {
        ops.set_draw_mode(*ops.cursor, 0, 0, tpage, nullptr);
        ops.cell_add_prim(pos_x, pos_y, -1, static_cast<i32>(kPrimSizeDrMode));
        u8* const prim = *ops.cursor;
        ops.set_poly_ft4(prim);
        ops.set_shade_tex(prim, 0);
        fill_pair_row_corners(actor, scratch, params.scale_src, i);

        const i32 x0 = (static_cast<i32>(scratch[0].x) + 0x4000) << 9;
        const i32 y0 = (static_cast<i32>(scratch[0].y) + 0x4000) << 9;
        scratch[0].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 - pos_z - kArea168InitZOffset);
        scratch[2].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 - pos_z);
        const i32 x1 = (static_cast<i32>(scratch[1].x) + 0x4000) << 9;
        const i32 y1 = (static_cast<i32>(scratch[1].y) + 0x4000) << 9;
        scratch[1].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 - pos_z - kArea168InitZOffset);
        scratch[3].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 - pos_z);

        const u32 tile = (static_cast<u32>(actor[kActorDirectionOffset]) << 21) | static_cast<u32>(gravity + i);
        project_and_apply_quad(ops, scratch, prim, tile);
        ops.cell_add_prim(pos_x, pos_y, -1, static_cast<i32>(kPrimSizePolyFt4));
    }
}

inline void update_floor_pair(const PrimOps& ops, const u8* actor, SVector* scratch,
                              const FloorPairParams& params) noexcept {
    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i32 pos_x = read_at<i32>(actor, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(actor, kActorPosYOffset);
    const u16 pos_z = static_cast<u16>(coord_int(read_at<i32>(actor, kActorPosZOffset)));
    if (dir_nonzero) {
        set_quad_axis(scratch, true,
                      static_cast<i16>(((coord_int(pos_y) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    } else {
        set_quad_axis(scratch, false,
                      static_cast<i16>(((coord_int(pos_x) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    }
    scratch[0].z = static_cast<i16>(pos_z - params.top_z);
    scratch[1].z = scratch[0].z;
    scratch[2].z = static_cast<i16>(pos_z);
    scratch[3].z = scratch[2].z;

    const i16 sx = read_at<i16>(actor, kActorScreenXOffset);
    const u32 dir_bits = static_cast<u32>(actor[kActorDirectionOffset]) << 21;
    for (i32 i = 0; i < 2; ++i) {
        u8* const prim = *ops.cursor;
        ops.set_poly_ft4(prim);
        ops.set_shade_tex(prim, 0);
        fill_pair_row_corners(actor, scratch, params.scale_src, i);
        const u32 tile = dir_bits | params.base_tile_word | static_cast<u32>(sx + i);
        project_and_apply_quad(ops, scratch, prim, tile);
        ops.cell_add_prim(pos_x, pos_y, static_cast<i8>(params.layer_arg), static_cast<i32>(kPrimSizePolyFt4));
    }

    const u16 sort_key = read_at<u16>(actor, kActorSortKeyOffset);
    if (sort_key == 0u) {
        return;
    }
    u8* const prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    ops.set_shade_tex(prim, 0);
    if (dir_nonzero) {
        const i16 px = static_cast<i16>(coord_int(pos_x));
        const i16 a = static_cast<i16>((px << 7) - 0x40C0);
        const i16 b = static_cast<i16>(((px - 0x81) << 7) | kFloorQuadHalfBias);
        set_quad_pair_xy(scratch, false, a, b);
    } else {
        const i16 py = static_cast<i16>(coord_int(pos_y));
        const i16 a = static_cast<i16>(((py - 0x81) << 7) | kFloorQuadHalfBias);
        const i16 b = static_cast<i16>((py << 7) - 0x40C0);
        set_quad_pair_xy(scratch, true, a, b);
    }
    if (params.use_extra_z) {
        scratch[0].z = static_cast<i16>(pos_z - params.extra_z);
        scratch[1].z = scratch[0].z;
    }
    project_and_apply_quad(ops, scratch, prim,
                           read_at<u32>(params.extra_quads_bytes, static_cast<usize>(sort_key) * 4u));
    ops.cell_add_prim(pos_x, pos_y, 0, static_cast<i32>(kPrimSizePolyFt4));
}

} // namespace bof3::area_overlay_ops
