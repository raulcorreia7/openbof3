#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

namespace bof3::menu_bmagic_overlay_ops {

// Verified LP64 PSX primitive sizes and field offsets.
inline constexpr usize kPrimSizeDrMode = 0x10u;
inline constexpr usize kPrimSizePolyFt4 = 0x2Cu;
inline constexpr usize kPrimRgb0Offset = 0x08u;
inline constexpr usize kPolyFt4X0Offset = 0x0Cu;
inline constexpr usize kPolyFt4U0Offset = 0x10u;
inline constexpr usize kPolyFt4ClutOffset = 0x12u;
inline constexpr usize kPolyFt4X1Offset = 0x14u;
inline constexpr usize kPolyFt4U1Offset = 0x18u;
inline constexpr usize kPolyFt4TpageOffset = 0x1Au;
inline constexpr usize kPolyFt4X2Offset = 0x1Cu;
inline constexpr usize kPolyFt4U2Offset = 0x20u;
inline constexpr usize kPolyFt4X3Offset = 0x24u;
inline constexpr usize kPolyFt4U3Offset = 0x28u;

inline constexpr usize kPartyMemberArgCountOffset = 0x09u;
inline constexpr usize kPartyMemberTimerOffset = 0x0Au;
inline constexpr usize kPartyMemberScreenXOffset = 0x2Eu;
inline constexpr usize kPartyMemberScreenYOffset = 0x30u;
inline constexpr usize kPartyMemberPosXOffset = 0x34u;
inline constexpr usize kPartyMemberPosYOffset = 0x38u;

inline constexpr u16 kTpageDepth4Bit = 0u;
inline constexpr u16 kTpageAbrAdd = 1u;
inline constexpr u16 kTpageAbrSub = 2u;
inline constexpr u16 kEffectDrawModeTpageX = 320u;
inline constexpr u16 kEffectQuadTpageX = 832u;
inline constexpr u16 kEffectQuadTpageY = 256u;
inline constexpr u16 kEffectQuadClutX = 32u;
inline constexpr u16 kEffectQuadClutY = 506u;

inline constexpr i32 kQuadAngle0 = 512;
inline constexpr i32 kQuadAngle1 = 1536;
inline constexpr i32 kQuadAngle2 = 3584;
inline constexpr i32 kQuadAngle3 = 2560;
inline constexpr u8 kQuadU0 = 128u;
inline constexpr u8 kQuadV0 = 32u;
inline constexpr u8 kQuadU1 = 160u;
inline constexpr u8 kQuadV1 = 64u;

template <typename T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    return bof3::domain::state::read_at<T>(base, offset);
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    bof3::domain::state::write_at<T>(base, offset, value);
}

[[nodiscard]] constexpr i32 fixed_mul_q12(i32 a, i32 b) noexcept {
    return (a * b) >> 12;
}

inline void write_xy(u8* prim, usize offset, i16 x, i16 y) noexcept {
    write_at<i16>(prim, offset, x);
    write_at<i16>(prim, offset + 2u, y);
}

inline void write_uv(u8* prim, usize offset, u8 u, u8 v) noexcept {
    prim[offset] = u;
    prim[offset + 1u] = v;
}

struct EffectQuadOps {
    u8** cursor = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, void* tw) = nullptr;
    void (*set_poly_ft4)(void* prim) = nullptr;
    void (*set_semi_trans)(void* prim, i32 abe) = nullptr;
    void (*cell_add_prim)(i32 x, i32 y, i32 offset, i32 size) = nullptr;
    u16 (*get_tpage)(i32 tp, i32 abr, i32 x, i32 y) = nullptr;
    u16 (*get_clut)(i32 x, i32 y) = nullptr;
    i32 (*rcos_fn)(i32 angle) = nullptr;
    i32 (*rsin_fn)(i32 angle) = nullptr;
};

inline void draw_textured_quad(const EffectQuadOps& ops, const u8* member, u8* scratch_halves) noexcept {
    const u16 dm_tpage = ops.get_tpage(kTpageDepth4Bit, kTpageAbrSub, kEffectDrawModeTpageX, kEffectQuadTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 1, dm_tpage, nullptr);
    const i32 pos_x = read_at<i32>(member, kPartyMemberPosXOffset);
    const i32 pos_y = read_at<i32>(member, kPartyMemberPosYOffset);
    ops.cell_add_prim(pos_x, pos_y, 2, static_cast<i32>(kPrimSizeDrMode));

    const i16 radius = static_cast<i16>(static_cast<i32>(member[kPartyMemberArgCountOffset]) << 1);
    const i16 shade = static_cast<i16>(static_cast<i32>(member[kPartyMemberTimerOffset]) << 3);
    write_at<i16>(scratch_halves, 0u, radius);
    write_at<i16>(scratch_halves, 4u, shade);

    u8* const prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    ops.set_semi_trans(prim, 1);

    const i16 sx = read_at<i16>(member, kPartyMemberScreenXOffset);
    const i16 sy = read_at<i16>(member, kPartyMemberScreenYOffset);
    write_xy(prim, kPolyFt4X0Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle0), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle0), radius)));
    write_xy(prim, kPolyFt4X1Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle1), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle1), radius)));
    write_xy(prim, kPolyFt4X2Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle2), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle2), radius)));
    write_xy(prim, kPolyFt4X3Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle3), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle3), radius)));

    write_at<u16>(prim, kPolyFt4TpageOffset,
                  ops.get_tpage(kTpageDepth4Bit, kTpageAbrSub, kEffectQuadTpageX, kEffectQuadTpageY));
    write_at<u16>(prim, kPolyFt4ClutOffset, ops.get_clut(kEffectQuadClutX, kEffectQuadClutY));
    write_uv(prim, kPolyFt4U0Offset, kQuadU0, kQuadV0);
    write_uv(prim, kPolyFt4U1Offset, kQuadU1, kQuadV0);
    write_uv(prim, kPolyFt4U2Offset, kQuadU0, kQuadV1);
    write_uv(prim, kPolyFt4U3Offset, kQuadU1, kQuadV1);

    const u8 c = static_cast<u8>(shade);
    prim[kPrimRgb0Offset] = c;
    prim[kPrimRgb0Offset + 1u] = c;
    prim[kPrimRgb0Offset + 2u] = c;
    ops.cell_add_prim(pos_x, pos_y, 2, static_cast<i32>(kPrimSizePolyFt4));
}

} // namespace bof3::menu_bmagic_overlay_ops
