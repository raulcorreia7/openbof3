#pragma once

#include <bof3/domain/ui/memory_layout.hpp>

#include <array>
#include <cstring>

namespace bof3::domain::ui {

// PSX GPU primitive packet byte offsets (POLY_FT4 / SPRT_8 / TILE).
inline constexpr usize kPrimX0Offset = 0x0Cu;
inline constexpr usize kPrimY0Offset = 0x0Eu;
inline constexpr usize kPrimU0Offset = 0x10u;
inline constexpr usize kPrimV0Offset = 0x11u;
inline constexpr usize kPrimClutOffset = 0x12u;
inline constexpr usize kPrimX1Offset = 0x14u;
inline constexpr usize kPrimY1Offset = 0x16u;
inline constexpr usize kPrimU1Offset = 0x18u;
inline constexpr usize kPrimV1Offset = 0x19u;
inline constexpr usize kPrimTpageOffset = 0x1Au;
inline constexpr usize kPrimX2Offset = 0x1Cu;
inline constexpr usize kPrimY2Offset = 0x1Eu;
inline constexpr usize kPrimU2Offset = 0x20u;
inline constexpr usize kPrimV2Offset = 0x21u;
inline constexpr usize kPrimX3Offset = 0x24u;
inline constexpr usize kPrimY3Offset = 0x26u;
inline constexpr usize kPrimU3Offset = 0x28u;
inline constexpr usize kPrimV3Offset = 0x29u;
inline constexpr usize kTileWOffset = 0x10u;
inline constexpr usize kTileHOffset = 0x12u;

inline constexpr u16 kScrollbarTpageX = 832u;
inline constexpr u16 kScrollbarTpageY = 256u;
inline constexpr u16 kScrollbarClutX = 176u;
inline constexpr u16 kGlyphClutX = 192u;
inline constexpr u16 kIconAltClutX = 224u;
inline constexpr u8 kWindowShadeNormal = 0xACu;
inline constexpr u8 kWindowShadeDark = 0x48u;
inline constexpr u16 kWindowSplitWidth = 256u;
inline constexpr u8 kWindowSliceWidth = 4u;

struct RGBColor {
    u8 r{};
    u8 g{};
    u8 b{};
};

[[nodiscard]] constexpr RGBColor unpack_rgb555(u16 color) noexcept {
    return RGBColor{
        .r = static_cast<u8>((color & 0x1Fu) << 3),
        .g = static_cast<u8>(((color >> 5) & 0x1Fu) << 3),
        .b = static_cast<u8>(((color >> 10) & 0x1Fu) << 3),
    };
}

inline void draw_window_slice(const PrimOps& ops, u8* prim, i16 x, i16 y, i16 w, i16 h, u8 u, u8 v, u8 uw, u8 vh) {
    set_xy(prim, kPrimX0Offset, x, y);
    set_xy(prim, kPrimX1Offset, static_cast<i16>(x + w), y);
    set_xy(prim, kPrimX2Offset, x, static_cast<i16>(y + h));
    set_xy(prim, kPrimX3Offset, static_cast<i16>(x + w), static_cast<i16>(y + h));
    prim[kPrimU0Offset] = u;
    prim[kPrimV0Offset] = v;
    prim[kPrimU1Offset] = static_cast<u8>(u + uw);
    prim[kPrimV1Offset] = v;
    prim[kPrimU2Offset] = u;
    prim[kPrimV2Offset] = static_cast<u8>(v + vh);
    prim[kPrimU3Offset] = static_cast<u8>(u + uw);
    prim[kPrimV3Offset] = static_cast<u8>(v + vh);
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizePolyFt4);
}

inline void draw_window_body(const PrimOps& ops, const u8* src, u16 x, u16 y, u16 width, u16 height) {
    u8* prim = nullptr;
    if (width < kWindowSplitWidth) {
        prim = *ops.cursor;
        std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
        draw_window_slice(ops, prim, static_cast<i16>(x + kWindowSliceWidth), static_cast<i16>(y),
                          static_cast<i16>(width - 8u), static_cast<i16>(height), 0u, 0u, static_cast<u8>(width - 8u),
                          static_cast<u8>(height));
        return;
    }
    const auto half = static_cast<u16>(width >> 1);
    prim = *ops.cursor;
    std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
    draw_window_slice(ops, prim, static_cast<i16>(x + kWindowSliceWidth), static_cast<i16>(y),
                      static_cast<i16>(half - kWindowSliceWidth), static_cast<i16>(height), 0u, 0u,
                      static_cast<u8>(half - kWindowSliceWidth), static_cast<u8>(height));
    prim = *ops.cursor;
    std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
    draw_window_slice(ops, prim, static_cast<i16>(x + half), static_cast<i16>(y),
                      static_cast<i16>(half - kWindowSliceWidth), static_cast<i16>(height), 0u, 0u,
                      static_cast<u8>(half - kWindowSliceWidth), static_cast<u8>(height));
}

inline void draw_window(const PrimOps& ops, u16 x, u16 y, u16 width, u16 height, i32 frame_flags, u8 palette) {
    const auto flags = static_cast<u8>(frame_flags);
    const i32 style = frame_flags & 0x0F;
    const u8 color = (style == 1) ? kWindowShadeDark : kWindowShadeNormal;
    const auto font_tpage = static_cast<i32>(make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf,
                                                        gfx_ui_ops::kFontTpageX, gfx_ui_ops::kFontTpageY));
    gfx_ui_ops::emit_draw_mode_with_rect(ops, 0, gfx_ui_ops::kUiTexwinY, 16, 16, font_tpage);
    u8* prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    const auto clut_x =
        static_cast<u16>((style == 2) ? ((static_cast<u32>(palette) << 5) | 0x10u) : (static_cast<u32>(palette) << 5));
    const auto clut_y = static_cast<u16>(kStagePaletteY + 1);
    if (style == 2) {
        set_semi_trans(prim, true);
    }
    set_rgb(prim, gfx_ui_ops::kPrimRgbOffset, color, color, color);
    write_at<u16>(prim, kPrimClutOffset, make_clut(clut_x, clut_y));
    write_at<u16>(prim, kPrimTpageOffset, static_cast<u16>(font_tpage));
    draw_window_slice(ops, prim, static_cast<i16>(x), static_cast<i16>(y), kWindowSliceWidth, static_cast<i16>(height),
                      static_cast<u8>(x), static_cast<u8>(y), kWindowSliceWidth, static_cast<u8>(height));
    if ((flags & 0x80u) != 0u) {
        write_at<i16>(prim, kPrimY0Offset, static_cast<i16>(read_at<i16>(prim, kPrimY0Offset) + kWindowSliceWidth));
        prim[kPrimV0Offset] = static_cast<u8>(prim[kPrimV0Offset] + kWindowSliceWidth);
    }
    if ((flags & 0x20u) != 0u) {
        write_at<i16>(prim, kPrimY2Offset, static_cast<i16>(read_at<i16>(prim, kPrimY2Offset) - kWindowSliceWidth));
        prim[kPrimV2Offset] = static_cast<u8>(prim[kPrimV2Offset] - kWindowSliceWidth);
    }
    const auto* src = prim;
    draw_window_body(ops, src, x, y, width, height);
    prim = *ops.cursor;
    std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
    draw_window_slice(ops, prim, static_cast<i16>(x + width - kWindowSliceWidth), static_cast<i16>(y),
                      kWindowSliceWidth, static_cast<i16>(height), static_cast<u8>(x + width - kWindowSliceWidth),
                      static_cast<u8>(y), kWindowSliceWidth, static_cast<u8>(height));
    if ((flags & 0x40u) != 0u) {
        write_at<i16>(prim, kPrimY1Offset, static_cast<i16>(read_at<i16>(prim, kPrimY1Offset) + kWindowSliceWidth));
        prim[kPrimV1Offset] = static_cast<u8>(prim[kPrimV1Offset] + kWindowSliceWidth);
    }
    if ((flags & 0x10u) != 0u) {
        write_at<i16>(prim, kPrimY3Offset, static_cast<i16>(read_at<i16>(prim, kPrimY3Offset) - kWindowSliceWidth));
        prim[kPrimV3Offset] = static_cast<u8>(prim[kPrimV3Offset] - kWindowSliceWidth);
    }
    gfx_ui_ops::emit_draw_mode_with_rect(ops, 0, 0, 256, 256, font_tpage);
}

inline void draw_ui_glyph(const PrimOps& ops, void (*set_sprt8)(void*), i32 sprite_x, i32 sprite_y, i32 tex_index,
                          i32 dimmed) {
    ops.add_draw_mode(static_cast<i32>(make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf,
                                                  gfx_ui_ops::kFontTpageX, gfx_ui_ops::kFontTpageY)));
    u8* const sprite = *ops.cursor;
    set_sprt8(sprite);
    const u8 shade = ((dimmed & 0xFF) == 0) ? 127u : 40u;
    set_rgb(sprite, gfx_ui_ops::kPrimRgbOffset, shade, shade, shade);
    set_xy(sprite, kPrimX0Offset, static_cast<i16>(sprite_x + 1), static_cast<i16>(sprite_y));
    sprite[kPrimU0Offset] = static_cast<u8>((tex_index & 0xFF) * 8 - 56);
    sprite[kPrimV0Offset] = 248u;
    write_at<u16>(sprite, kPrimClutOffset, make_clut(kGlyphClutX, static_cast<u16>(kStagePaletteY)));
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizeSprt8);
}

inline void draw_ui_icon(const PrimOps& ops, void (*set_sprt8)(void*), i32 sprite_x, i32 sprite_y, i32 icon_id,
                         i32 dimmed) {
    ops.add_draw_mode(static_cast<i32>(make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf,
                                                  gfx_ui_ops::kFontTpageX, gfx_ui_ops::kFontTpageY)));
    u8* const sprite = *ops.cursor;
    set_sprt8(sprite);
    const u8 shade = ((dimmed & 0xFF) == 0) ? 128u : 64u;
    set_rgb(sprite, gfx_ui_ops::kPrimRgbOffset, shade, shade, shade);
    set_xy(sprite, kPrimX0Offset, static_cast<i16>(sprite_x), static_cast<i16>(sprite_y));
    const auto id = static_cast<u8>(icon_id);
    sprite[kPrimU0Offset] = static_cast<u8>(id * 8u + 56u);
    sprite[kPrimV0Offset] = 248u;
    const u16 clut_x = (id == 1u || id == 3u || id == 0x0Fu) ? kIconAltClutX : kGlyphClutX;
    write_at<u16>(sprite, kPrimClutOffset, make_clut(clut_x, static_cast<u16>(kStagePaletteY)));
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizeSprt8);
}

inline void draw_window_frame(const PrimOps& ops, u16 color, i16 fx, i16 fy, i16 fw, i16 fh, i32 mode_pair_flag) {
    const i32 mode_a = (mode_pair_flag & 1) ? 2 : 1;
    const i32 mode_b = (mode_pair_flag & 1) ? 1 : 2;
    const RGBColor rgb = unpack_rgb555(color);
    const auto bottom = static_cast<i16>(fy + fh);
    const auto right = static_cast<i16>(fx + fw);
    gfx_ui_ops::draw_line(ops, fx, fy, fx, static_cast<i16>(bottom - 1), rgb.r, rgb.g, rgb.b, mode_a);
    gfx_ui_ops::draw_line(ops, fx, bottom, static_cast<i16>(right - 1), bottom, rgb.r, rgb.g, rgb.b, mode_b);
    gfx_ui_ops::draw_line(ops, right, bottom, right, static_cast<i16>(fy + 1), rgb.r, rgb.g, rgb.b, mode_b);
    gfx_ui_ops::draw_line(ops, right, fy, static_cast<i16>(fx + 1), fy, rgb.r, rgb.g, rgb.b, mode_a);
}

inline void draw_window_outline(const PrimOps& ops, u16 color, i32 x, i32 y, i32 width, i32 height, i32 flags) {
    const i32 mode_a = (flags & 1) ? 2 : 1;
    const i32 mode_b = (flags & 1) ? 1 : 2;
    const RGBColor rgb = unpack_rgb555(color);
    std::array<i16, 4u> c{};
    const auto bits = static_cast<u8>(flags >> 4);
    for (usize i = 0; i < 4u; ++i) {
        c[i] = ((bits & (1u << i)) != 0u) ? 3 : 0;
    }
    const auto left = static_cast<i16>(x);
    const auto top = static_cast<i16>(y);
    const auto right = static_cast<i16>(x + width);
    const auto bottom = static_cast<i16>(y + height);
    gfx_ui_ops::draw_line(ops, left, static_cast<i16>(top + c[0]), left, static_cast<i16>(bottom - c[2] - 1), rgb.r,
                          rgb.g, rgb.b, mode_a);
    if (c[0] != 0) {
        gfx_ui_ops::draw_line(ops, left, static_cast<i16>(bottom - c[2] - 1), static_cast<i16>(left + c[2]), bottom,
                              rgb.r, rgb.g, rgb.b, mode_b);
    }
    gfx_ui_ops::draw_line(ops, static_cast<i16>(left + c[2]), bottom, static_cast<i16>(right - c[3] - 1), bottom, rgb.r,
                          rgb.g, rgb.b, mode_b);
    if (c[1] != 0) {
        gfx_ui_ops::draw_line(ops, static_cast<i16>(right - c[3] - 1), bottom, right, static_cast<i16>(bottom - c[3]),
                              rgb.r, rgb.g, rgb.b, mode_b);
    }
    gfx_ui_ops::draw_line(ops, right, static_cast<i16>(bottom - c[3]), right, static_cast<i16>(top + c[1] + 1), rgb.r,
                          rgb.g, rgb.b, mode_b);
    if (c[2] != 0) {
        gfx_ui_ops::draw_line(ops, right, static_cast<i16>(top + c[1] + 1), static_cast<i16>(right - c[1]), top, rgb.r,
                              rgb.g, rgb.b, mode_a);
    }
    gfx_ui_ops::draw_line(ops, static_cast<i16>(right - c[1]), top, static_cast<i16>(left + c[0] + 1), top, rgb.r,
                          rgb.g, rgb.b, mode_a);
    if (c[3] != 0) {
        gfx_ui_ops::draw_line(ops, static_cast<i16>(left + c[0] + 1), top, left, static_cast<i16>(top + c[0]), rgb.r,
                              rgb.g, rgb.b, mode_a);
    }
}

inline void draw_list_scrollbar(const PrimOps& ops, const u8* marks, u8 thumb_top, i16 x, i16 y, u8 thumb_size,
                                u8 total, u8 track_size) {
    for (u16 i = 0; i < total; ++i) {
        if (marks[i] == 0u) {
            continue;
        }
        u8* const tile = *ops.cursor;
        ops.set_tile(tile);
        const auto m0 = static_cast<u16>((static_cast<u32>(track_size) * i) / total + 3u);
        const auto m1 = static_cast<u16>((static_cast<u32>(track_size) * (i + 1u)) / total + 3u);
        set_xy(tile, kPrimX0Offset, static_cast<i16>(x + 4), static_cast<i16>(y + m0));
        write_at<i16>(tile, kTileWOffset, 3);
        write_at<i16>(tile, kTileHOffset, static_cast<i16>(m1 - m0));
        set_rgb(tile, gfx_ui_ops::kPrimRgbOffset, 0x80u, 0u, 0u);
        add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizeTile);
    }
    if (total == 0u) {
        return;
    }
    u8* const poly = *ops.cursor;
    ops.set_poly_ft4(poly);
    const auto top = static_cast<u16>(static_cast<u8>((track_size * thumb_top * 2u + total) / (total * 2u)) + 3u);
    const auto bottom = static_cast<i16>(y + top + (thumb_size * track_size) / total);
    set_xy(poly, kPrimX0Offset, x, static_cast<i16>(y + top));
    set_xy(poly, kPrimX1Offset, static_cast<i16>(x + 8), static_cast<i16>(y + top));
    set_xy(poly, kPrimX2Offset, x, bottom);
    set_xy(poly, kPrimX3Offset, static_cast<i16>(x + 8), bottom);
    poly[kPrimU0Offset] = 0x58u;
    poly[kPrimV0Offset] = 0x98u;
    poly[kPrimU1Offset] = 0x60u;
    poly[kPrimV1Offset] = 0x98u;
    poly[kPrimU2Offset] = 0x58u;
    poly[kPrimV2Offset] = 0x9Fu;
    poly[kPrimU3Offset] = 0x60u;
    poly[kPrimV3Offset] = 0x9Fu;
    write_at<u16>(
        poly, kPrimTpageOffset,
        make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf, kScrollbarTpageX, kScrollbarTpageY));
    write_at<u16>(poly, kPrimClutOffset, make_clut(kScrollbarClutX, static_cast<u16>(kStagePaletteY + 1)));
    set_rgb(poly, gfx_ui_ops::kPrimRgbOffset, 128u, 128u, 128u);
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizePolyFt4);
}

} // namespace bof3::domain::ui
