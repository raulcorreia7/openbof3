#pragma once

#include <bof3/domain/area/screen_slide.hpp>

namespace bof3::area {

// Verified LP64 PSX primitive sizes and field offsets.
inline constexpr usize kPrimSizeDrMode = 0x10u;
inline constexpr usize kPrimSizePolyFt4 = 0x2Cu;
inline constexpr usize kPolyFt4X0Offset = 0x0Cu;
inline constexpr usize kPolyFt4X1Offset = 0x14u;
inline constexpr usize kPolyFt4X2Offset = 0x1Cu;
inline constexpr usize kPolyFt4X3Offset = 0x24u;

// Verified LP64 Actor geometry offsets.
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorCounterOffset = 0x0Au;
inline constexpr usize kActorGravityOffset = 0x20u;
inline constexpr usize kActorScreenXOffset = 0x2Eu;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;

inline constexpr u32 kGfxLayerFieldScene = 6u;
inline constexpr u16 kTpageDepth8Bit = 1u;
inline constexpr u16 kTpageAbrHalf = 0u;
inline constexpr u16 kFloorQuadTpageX = 320u;
inline constexpr u16 kFloorQuadTpageY = 256u;

inline constexpr i32 kCellOffsetMinus1 = -1;
inline constexpr i32 kCellOffsetMinus2 = -2;

inline constexpr i32 kFloorOrigin = 0x80;
inline constexpr i32 kFloorOriginPrev = 0x7F;
inline constexpr i32 kFloorHalfBias = 0x40;
inline constexpr i32 kHeightBias = 0x4000;
inline constexpr i32 kArea139TopZ = 0x40;
inline constexpr i32 kArea139BottomZ = 0x180;
inline constexpr i32 kArea157ZHeight = 0x140;
inline constexpr i32 kArea169ZHeight = 0x180;
inline constexpr i32 kArea170ZHeight = 0x180;

inline constexpr u32 kArea139FloorQuadPart = 0x1500000u;
inline constexpr usize kArea157RowScaleOffset = 64u;
inline constexpr u32 kArea157TileBase = (0x150u << 16) | 0x117u;
inline constexpr u32 kArea169TileBase = (0x1251u << 16);
inline constexpr u32 kArea169TileStart = 0x10Cu;
inline constexpr u32 kArea170TileBase = (0x2551u << 16);
inline constexpr u32 kArea170TileStart = 0x127u;

struct SVector {
    i16 x = 0;
    i16 y = 0;
    i16 z = 0;
    i16 pad = 0;
};

struct PrimOps {
    u8** cursor = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, void* tw) = nullptr;
    void (*set_poly_ft4)(void* prim) = nullptr;
    void (*set_shade_tex)(void* prim, i32 tge) = nullptr;
    void (*gfx_add_prim)(u32 layer, i32 size) = nullptr;
    void (*cell_add_prim)(i32 x, i32 y, i32 offset, i32 size) = nullptr;
    void (*apply_tile_to_quad)(u32 tile, void* prim, i32 lit) = nullptr;
    i32 (*height_sample)(i32 x, i32 y) = nullptr;
    void (*rot_trans_pers4)(SVector* v0, SVector* v1, SVector* v2, SVector* v3, i32* p0, i32* p1, i32* p2, i32* p3,
                            i32* depth, i32* flag) = nullptr;
    u16 (*get_tpage)(i32 tp, i32 abr, i32 x, i32 y) = nullptr;
};

inline i32 coord_int_u16(const u8* actor, usize offset) noexcept {
    const i32 fixed = read_at<i32>(actor, offset);
    return static_cast<i32>(static_cast<u16>(fixed >> 16));
}

inline void set_quad_axis(SVector* vectors, bool horizontal, i16 value) noexcept {
    for (usize i = 0; i < 4u; ++i) {
        if (horizontal) {
            vectors[i].y = value;
        } else {
            vectors[i].x = value;
        }
    }
}

inline void set_quad_pair_axis(SVector* vectors, bool horizontal, i16 near_val, i16 far_val) noexcept {
    if (horizontal) {
        vectors[0].x = near_val;
        vectors[2].x = near_val;
        vectors[1].x = far_val;
        vectors[3].x = far_val;
    } else {
        vectors[0].y = near_val;
        vectors[2].y = near_val;
        vectors[1].y = far_val;
        vectors[3].y = far_val;
    }
}

inline void set_quad_z_pair(SVector* vectors, i16 top_z, i16 bottom_z) noexcept {
    vectors[0].z = top_z;
    vectors[1].z = top_z;
    vectors[2].z = bottom_z;
    vectors[3].z = bottom_z;
}

inline void init_axis_from_actor(const u8* actor, SVector* vectors) noexcept {
    const bool horizontal = actor[kActorDirectionOffset] != 0u;
    const i32 pos_fixed = read_at<i32>(actor, horizontal ? kActorPosYOffset : kActorPosXOffset);
    const i16 center = wrap_i16(((pos_fixed >> 16) - kFloorOrigin) * 128 | kFloorHalfBias);
    set_quad_axis(vectors, horizontal, center);
}

inline u8* begin_poly_ft4(const PrimOps& ops) {
    u8* prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    ops.set_shade_tex(prim, 0);
    return prim;
}

inline void project_and_apply_quad(const PrimOps& ops, u8* prim, SVector* vectors, u32 tile) {
    i32 depth = 0;
    i32 flag = 0;
    ops.rot_trans_pers4(
        &vectors[0], &vectors[1], &vectors[2], &vectors[3], reinterpret_cast<i32*>(prim + kPolyFt4X0Offset),
        reinterpret_cast<i32*>(prim + kPolyFt4X1Offset), reinterpret_cast<i32*>(prim + kPolyFt4X2Offset),
        reinterpret_cast<i32*>(prim + kPolyFt4X3Offset), &depth, &flag);
    ops.apply_tile_to_quad(tile, prim, 1);
}

inline void emit_draw_mode_cell(const PrimOps& ops, i32 pos_x, i32 pos_y, i32 cell_offset) {
    const u16 tpage = ops.get_tpage(kTpageDepth8Bit, kTpageAbrHalf, kFloorQuadTpageX, kFloorQuadTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 0, tpage, nullptr);
    ops.cell_add_prim(pos_x, pos_y, cell_offset, static_cast<i32>(kPrimSizeDrMode));
}

inline void emit_draw_mode_gfx(const PrimOps& ops) {
    const u16 tpage = ops.get_tpage(kTpageDepth8Bit, kTpageAbrHalf, kFloorQuadTpageX, kFloorQuadTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 0, tpage, nullptr);
    ops.gfx_add_prim(kGfxLayerFieldScene, static_cast<i32>(kPrimSizeDrMode));
}

inline void sample_floor_heights(const PrimOps& ops, SVector* vectors, i32 z_top, i32 z_bottom) {
    const i32 x0 = static_cast<i32>(static_cast<u32>(vectors[0].x + kHeightBias) << 9);
    const i32 y0 = static_cast<i32>(static_cast<u32>(vectors[0].y + kHeightBias) << 9);
    vectors[0].z = wrap_i16(-ops.height_sample(x0, y0) / 2 + z_top);
    vectors[2].z = wrap_i16(-ops.height_sample(x0, y0) / 2 + z_bottom);
    const i32 x1 = static_cast<i32>(static_cast<u32>(vectors[1].x + kHeightBias) << 9);
    const i32 y1 = static_cast<i32>(static_cast<u32>(vectors[1].y + kHeightBias) << 9);
    vectors[1].z = wrap_i16(-ops.height_sample(x1, y1) / 2 + z_top);
    vectors[3].z = wrap_i16(-ops.height_sample(x1, y1) / 2 + z_bottom);
}

inline void fill_scaled_pair(const u8* actor, SVector* vectors, i8 bias, i32 edge_near, i32 edge_far,
                             bool subtract_offset, bool invert_horizontal_bias) {
    const bool horizontal = actor[kActorDirectionOffset] != 0u;
    const i32 move_fixed = read_at<i32>(actor, horizontal ? kActorPosXOffset : kActorPosYOffset);
    const i16 screen_y = read_at<i16>(actor, kActorScreenYOffset);
    const i16 product = wrap_i16(static_cast<i32>(screen_y) * static_cast<i32>(bias));
    const bool swap = subtract_offset && horizontal && invert_horizontal_bias;
    const i16 off0 = wrap_i16(static_cast<i32>(product) + (swap ? -kFloorHalfBias : kFloorHalfBias));
    const i16 off1 = wrap_i16(static_cast<i32>(product) + (swap ? kFloorHalfBias : -kFloorHalfBias));
    const i32 base_near = ((move_fixed >> 16) - edge_near) * 128;
    const i32 base_far = ((move_fixed >> 16) - edge_far) * 128;
    const bool negate = subtract_offset && horizontal;
    const i16 near_val = negate ? wrap_i16(base_near - off0) : wrap_i16(base_near + off0);
    const i16 far_val = negate ? wrap_i16(base_far - off1) : wrap_i16(base_far + off1);
    set_quad_pair_axis(vectors, horizontal, near_val, far_val);
}

inline void update_area139_floor_quad(const PrimOps& ops, const u8* actor, SVector* vectors) {
    const i32 pos_x = read_at<i32>(actor, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(actor, kActorPosYOffset);
    const i16 screen_x = read_at<i16>(actor, kActorScreenXOffset);
    const i16 screen_y = read_at<i16>(actor, kActorScreenYOffset);
    const bool horizontal = actor[kActorDirectionOffset] != 0u;

    emit_draw_mode_cell(ops, pos_x, pos_y, kCellOffsetMinus2);
    u8* prim = begin_poly_ft4(ops);
    init_axis_from_actor(actor, vectors);

    const i32 move_fixed = horizontal ? pos_x : pos_y;
    const i32 base_near = ((move_fixed >> 16) - kFloorOriginPrev) * 128;
    const i32 base_far = ((move_fixed >> 16) - kFloorOrigin) * 128;
    const i16 near_val = horizontal
                             ? wrap_i16(base_near - static_cast<i32>(static_cast<u16>(screen_y) - kFloorHalfBias))
                             : wrap_i16(base_near + static_cast<i32>(static_cast<u16>(screen_y) + kFloorHalfBias));
    const i16 far_val = horizontal ? wrap_i16(base_far - static_cast<i32>(static_cast<u16>(screen_y) + kFloorHalfBias))
                                   : wrap_i16(base_far + static_cast<i32>(static_cast<i16>(screen_y - kFloorHalfBias)));
    set_quad_pair_axis(vectors, horizontal, near_val, far_val);

    sample_floor_heights(ops, vectors, kArea139TopZ, kArea139BottomZ);
    const u32 tile = (static_cast<u32>(actor[kActorDirectionOffset]) << 21) | kArea139FloorQuadPart |
                     static_cast<u32>(static_cast<i32>(screen_x));
    project_and_apply_quad(ops, prim, vectors, tile);
    ops.cell_add_prim(pos_x, pos_y, kCellOffsetMinus2, static_cast<i32>(kPrimSizePolyFt4));
}

inline void update_area157_floor_quad(const PrimOps& ops, const u8* actor, SVector* vectors, const u8* spawns) {
    const i32 pos_x = read_at<i32>(actor, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(actor, kActorPosYOffset);
    const u32 dir = actor[kActorDirectionOffset];
    const u8 counter = actor[kActorCounterOffset];
    const i8 bias = static_cast<i8>(spawns[kArea157RowScaleOffset + counter]);

    emit_draw_mode_cell(ops, pos_x, pos_y, kCellOffsetMinus2);
    u8* prim = begin_poly_ft4(ops);
    init_axis_from_actor(actor, vectors);
    fill_scaled_pair(actor, vectors, bias, kFloorOriginPrev, kFloorOrigin, true, true);

    const i32 z_base = coord_int_u16(actor, kActorPosZOffset);
    set_quad_z_pair(vectors, wrap_i16(z_base - kArea157ZHeight), wrap_i16(z_base));

    const u32 flip = static_cast<u32>(counter) ^ (dir == 0u ? 1u : 0u);
    const u32 tile = kArea157TileBase | (dir << 21) | (flip << 16);
    project_and_apply_quad(ops, prim, vectors, tile);
    ops.cell_add_prim(pos_x, pos_y, kCellOffsetMinus2, static_cast<i32>(kPrimSizePolyFt4));
}

inline void update_area169_floor_pair(const PrimOps& ops, const u8* actor, SVector* vectors, const u8* scales) {
    init_axis_from_actor(actor, vectors);
    const i32 z_base = coord_int_u16(actor, kActorPosZOffset);
    set_quad_z_pair(vectors, wrap_i16(z_base - kArea169ZHeight), wrap_i16(z_base));
    emit_draw_mode_gfx(ops);

    const u32 dir = actor[kActorDirectionOffset];
    for (u32 i = 0; i < 2u; ++i) {
        u8* prim = begin_poly_ft4(ops);
        fill_scaled_pair(actor, vectors, static_cast<i8>(scales[i]), kFloorOriginPrev, kFloorOrigin, false, false);
        const u32 tile = (dir << 21) | kArea169TileBase | (kArea169TileStart - i);
        project_and_apply_quad(ops, prim, vectors, tile);
        ops.gfx_add_prim(kGfxLayerFieldScene, static_cast<i32>(kPrimSizePolyFt4));
    }
}

inline void update_area170_floor_pair(const PrimOps& ops, const u8* actor, SVector* vectors, const u8* scales) {
    init_axis_from_actor(actor, vectors);
    emit_draw_mode_gfx(ops);

    const i32 z_base = coord_int_u16(actor, kActorPosZOffset);
    const u32 dir = actor[kActorDirectionOffset];
    for (u32 i = 0; i < 2u; ++i) {
        u8* prim = begin_poly_ft4(ops);
        fill_scaled_pair(actor, vectors, static_cast<i8>(scales[i]), kFloorOriginPrev, kFloorOrigin, false, false);
        sample_floor_heights(ops, vectors, -z_base - kArea170ZHeight, -z_base);
        const u32 tile = (dir << 21) | kArea170TileBase | (kArea170TileStart - i);
        project_and_apply_quad(ops, prim, vectors, tile);
        ops.gfx_add_prim(kGfxLayerFieldScene, static_cast<i32>(kPrimSizePolyFt4));
    }
}

inline void update_area174_floor_pair(const PrimOps& ops, const u8* actor, SVector* vectors, const u8* scales) {
    const i32 pos_x = read_at<i32>(actor, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(actor, kActorPosYOffset);
    const i16 screen_x = read_at<i16>(actor, kActorScreenXOffset);
    const i32 z_base = coord_int_u16(actor, kActorPosZOffset);
    const bool horizontal = actor[kActorDirectionOffset] != 0u;
    const u32 dir = actor[kActorDirectionOffset];
    const u32 gravity = read_at<u32>(actor, kActorGravityOffset);

    init_axis_from_actor(actor, vectors);
    set_quad_z_pair(vectors, wrap_i16(z_base - screen_x), wrap_i16(z_base));

    for (u32 i = 0; i < 2u; ++i) {
        emit_draw_mode_cell(ops, pos_x, pos_y, kCellOffsetMinus1);
        u8* prim = begin_poly_ft4(ops);
        const i32 edge = horizontal ? (kFloorOrigin - static_cast<i32>(i)) : (kFloorOriginPrev + static_cast<i32>(i));
        fill_scaled_pair(actor, vectors, static_cast<i8>(scales[i]), edge, edge, true, false);
        const u32 tile = (dir << 21) | (gravity + i);
        project_and_apply_quad(ops, prim, vectors, tile);
        ops.cell_add_prim(pos_x, pos_y, kCellOffsetMinus1, static_cast<i32>(kPrimSizePolyFt4));
    }
}

} // namespace bof3::area
