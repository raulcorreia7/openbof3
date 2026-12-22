#pragma once

#include <bof3/types.hpp>

#include <cstring>
#include <utility>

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

inline constexpr usize kMenuPanelStride = 0x28u;
inline constexpr usize kMenuPanelStateOffset = 0x03u;
inline constexpr usize kMenuPanelCardFirst = 8u;
inline constexpr u8 kMenuPanelIconBase = 4u;
inline constexpr u8 kMenuPanelSelectedIconState = 6u;
inline constexpr u8 kMenuPanelIdleIconState = 8u;
inline constexpr u8 kMenuPanelSelectedCardState = 4u;
inline constexpr u8 kMenuPanelIdleCardState = 6u;
inline constexpr usize kMenuPanelCursorIndex = 15u;
inline constexpr usize kMenuPanelOverlayIndex = 17u;

inline constexpr u32 kGfxLayerUi = 1u;
inline constexpr u16 kTpageDepth4Bit = 0u;
inline constexpr u16 kTpageAbrAdd = 1u;
inline constexpr u16 kTpageAbrSub = 2u;
inline constexpr u16 kFontTpageX = 960u;
inline constexpr u16 kFontTpageY = 0u;
inline constexpr u16 kFontAltTpageY = 256u;
inline constexpr u16 kStagePaletteY = 480u;
inline constexpr u16 kEffectDrawModeTpageX = 320u;
inline constexpr u16 kEffectQuadTpageX = 832u;
inline constexpr u16 kEffectQuadTpageY = 256u;
inline constexpr u16 kEffectQuadClutX = 32u;
inline constexpr u16 kEffectQuadClutY = 506u;

inline constexpr u32 kMenuSeCursor = 0x102u;
inline constexpr u8 kMenuSelectSkills = 5u;

inline constexpr u8 kGlyphEnd = 0u;
inline constexpr u8 kGlyphNewline = 1u;
inline constexpr u8 kGlyphSkip = 18u;
inline constexpr u8 kGlyphSkipAlt = 19u;
inline constexpr u8 kGlyphExtended = 21u;
inline constexpr u8 kGlyphSpace = 255u;
inline constexpr u8 kGlyphUpperBound = 0x5Bu;
inline constexpr i16 kGlyphHeight = 12;
inline constexpr i32 kGlyphCols = 21;
inline constexpr i32 kGlyphCellSize = 12;
inline constexpr i32 kGlyphExtendedOffset = 0x64;
inline constexpr i32 kGlyphLowerOffset = 0x23;

inline constexpr i32 kQuadAngle0 = 512;
inline constexpr i32 kQuadAngle1 = 1536;
inline constexpr i32 kQuadAngle2 = 3584;
inline constexpr i32 kQuadAngle3 = 2560;
inline constexpr u8 kQuadU0 = 128u;
inline constexpr u8 kQuadV0 = 32u;
inline constexpr u8 kQuadU1 = 160u;
inline constexpr u8 kQuadV1 = 64u;

template <typename T> inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(base + offset), sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&value), sizeof(T));
}

constexpr i32 fixed_mul_q12(i32 a, i32 b) noexcept {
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

inline void write_xywh(u8* prim, i16 x, i16 y, i16 w, i16 h) noexcept {
    write_xy(prim, kPolyFt4X0Offset, x, y);
    write_xy(prim, kPolyFt4X1Offset, static_cast<i16>(x + w), y);
    write_xy(prim, kPolyFt4X2Offset, x, static_cast<i16>(y + h));
    write_xy(prim, kPolyFt4X3Offset, static_cast<i16>(x + w), static_cast<i16>(y + h));
}

inline void write_uvwh(u8* prim, u8 u, u8 v, u8 w, u8 h) noexcept {
    write_uv(prim, kPolyFt4U0Offset, u, v);
    write_uv(prim, kPolyFt4U1Offset, static_cast<u8>(u + w), v);
    write_uv(prim, kPolyFt4U2Offset, u, static_cast<u8>(v + h));
    write_uv(prim, kPolyFt4U3Offset, static_cast<u8>(u + w), static_cast<u8>(v + h));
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

struct GlyphOps {
    u8** cursor = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, void* tw) = nullptr;
    void (*set_poly_ft4)(void* prim) = nullptr;
    void (*gfx_add_prim)(u32 layer, i32 size) = nullptr;
    u16 (*get_tpage)(i32 tp, i32 abr, i32 x, i32 y) = nullptr;
    u16 (*get_clut)(i32 x, i32 y) = nullptr;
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

inline void menu_start_cursor_reset(u8 window_clut, u8* config_select, u8* menu_phase_sub_step,
                                    u8* start_skills_command_cursor, u8* party_cursor, const u8* skills_party_cursor,
                                    void (*draw_clut_strip)(i32), void (*open_panels)(),
                                    void (*play_se)(u32)) noexcept {
    draw_clut_strip(window_clut);
    open_panels();
    play_se(kMenuSeCursor);
    const u8 pending = *skills_party_cursor;
    *config_select = kMenuSelectSkills;
    *start_skills_command_cursor = 0u;
    *menu_phase_sub_step = static_cast<u8>(*menu_phase_sub_step + 1u);
    *party_cursor = pending;
}

inline void menu_start_cards_highlight(u8* panels, i32 party_cursor, u8* battle_choice_phase,
                                       u8 (*count_order)(i32)) noexcept {
    u8 i = 0u;
    while (i < count_order(0)) {
        const bool selected = std::cmp_equal(i, party_cursor);
        panels[(static_cast<usize>(i) + kMenuPanelIconBase) * kMenuPanelStride + kMenuPanelStateOffset] =
            selected ? kMenuPanelSelectedIconState : kMenuPanelIdleIconState;
        panels[(static_cast<usize>(i) + kMenuPanelCardFirst) * kMenuPanelStride + kMenuPanelStateOffset] =
            selected ? kMenuPanelSelectedCardState : kMenuPanelIdleCardState;
        i = static_cast<u8>(i + 1u);
    }
    panels[kMenuPanelCursorIndex * kMenuPanelStride + kMenuPanelStateOffset] = 1u;
    *battle_choice_phase = 1u;
    panels[kMenuPanelOverlayIndex * kMenuPanelStride + kMenuPanelStateOffset] = 1u;
}

inline u8* draw_glyph_at(const GlyphOps& ops, i16 x, i16 y, u8 color, u8* cursor, u8 glyph_left,
                         u8 glyph_right) noexcept {
    ops.set_draw_mode(*ops.cursor, 0, 0, ops.get_tpage(kTpageDepth4Bit, kTpageAbrAdd, kFontTpageX, kFontTpageY),
                      nullptr);
    ops.gfx_add_prim(kGfxLayerUi, static_cast<i32>(kPrimSizeDrMode));

    u8* const prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    const u8 code = *cursor;
    if (code == kGlyphEnd || code == kGlyphNewline || code == kGlyphSpace) {
        return cursor + 1;
    }

    const i16 width = static_cast<i16>(static_cast<i32>(glyph_right) - static_cast<i32>(glyph_left));
    i32 glyph_index = 0;
    u16 tpage_y = kFontTpageY;
    if (code == kGlyphExtended) {
        cursor += 1;
        glyph_index = static_cast<i32>(*cursor) + kGlyphExtendedOffset;
    } else if (code == kGlyphSkip || code == kGlyphSkipAlt) {
        cursor += 1;
        glyph_index = *cursor;
        tpage_y = kFontAltTpageY;
    } else if (code < kGlyphUpperBound) {
        glyph_index = code;
    } else {
        glyph_index = static_cast<i32>(code) + kGlyphLowerOffset;
    }

    const u8 u = static_cast<u8>(glyph_left + static_cast<u8>(glyph_index % kGlyphCols) * kGlyphCellSize);
    const u8 v = static_cast<u8>(static_cast<u8>(glyph_index / kGlyphCols) * kGlyphCellSize);
    write_xywh(prim, x, y, width, kGlyphHeight);
    write_uvwh(prim, u, v, static_cast<u8>(width), static_cast<u8>(kGlyphHeight));
    prim[kPrimRgb0Offset] = 0x80u;
    prim[kPrimRgb0Offset + 1u] = 0x80u;
    prim[kPrimRgb0Offset + 2u] = 0x80u;
    write_at<u16>(prim, kPolyFt4ClutOffset, ops.get_clut((color & 0x0Fu) * 16, kStagePaletteY));
    write_at<u16>(prim, kPolyFt4TpageOffset, ops.get_tpage(kTpageDepth4Bit, kTpageAbrAdd, kFontTpageX, tpage_y));
    ops.gfx_add_prim(kGfxLayerUi, static_cast<i32>(kPrimSizePolyFt4));
    return cursor + 1;
}

} // namespace bof3::menu_bmagic_overlay_ops
