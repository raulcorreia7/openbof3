#pragma once

#include <bof3/domain/ui/gfx_primitives.hpp>
#include <bof3/types.hpp>

namespace bof3::gfx_ui_ops {

inline void window_draw_line(const PrimOps& ops, i16 start_x, i16 start_y, i16 end_x, i16 end_y, u8 gray) {
    u8* const prim = *ops.cursor;
    ops.set_line_f2(prim);
    set_rgb(prim, kPrimRgbOffset, gray, gray, gray);
    set_xy(prim, 0x0Cu, start_x, start_y);
    set_xy(prim, 0x10u, end_x, end_y);
    add_prim(ops, kGfxLayerUi, kPrimSizeLineF2);
}

inline void window_draw_box_outline(const PrimOps& ops, i32 x, i32 y, u8 width, u8 height) {
    u8* const line = *ops.cursor;
    ops.set_line_f4(line);
    const auto x0 = static_cast<i16>(x - 1);
    const auto y0 = static_cast<i16>(y - 1);
    const auto x1 = static_cast<i16>(x + width + 1);
    const auto y1 = static_cast<i16>(y + height + 1);
    set_rgb(line, kPrimRgbOffset, 120u, 120u, 120u);
    set_xy(line, 0x0Cu, x0, y0);
    set_xy(line, 0x10u, x1, y0);
    set_xy(line, 0x14u, x1, y1);
    set_xy(line, 0x18u, x0, y1);
    add_prim(ops, kGfxLayerUi, kPrimSizeLineF4);
    window_draw_line(ops, x0, y0, x0, y1, 0x78u);
}

inline void window_draw_panel_box(const PrimOps& ops, i8 window_style, i16 x, i16 y, u8 w, u8 h) {
    const auto font_tpage = static_cast<i32>(make_tpage(kTpageDepth4Bit, kTpageAbrHalf, kFontTpageX, kFontTpageY));
    const auto area_tpage = static_cast<i32>(make_tpage(kTpageDepth4Bit, kTpageAbrHalf, kAreaTpageX, 0u));
    const auto tile_w = static_cast<i16>(w + 1u);
    const auto tile_h = static_cast<i16>(h + 1u);

    ops.add_draw_mode(font_tpage);
    u8* const tile = *ops.cursor;
    ops.set_tile(tile);
    set_xy(tile, 0x0Cu, x, y);
    write_at<i16>(tile, 0x10u, tile_w);
    write_at<i16>(tile, 0x12u, tile_h);
    set_rgb(tile, kPrimRgbOffset, 0u, 0u, 0u);
    set_semi_trans(tile, true);
    add_prim(ops, kGfxLayerUi, kPrimSizeTile);

    emit_draw_mode_with_rect(ops, 0, kUiTexwinY, 16, 16, font_tpage);

    u8* const poly = *ops.cursor;
    ops.set_poly_gt4(poly);
    write_at<u16>(poly, 0x1Eu, static_cast<u16>(font_tpage));
    const auto clut_x = static_cast<u16>((static_cast<i32>(window_style) << 5) | 0x10);
    write_at<u16>(poly, 0x12u, make_clut(clut_x, static_cast<u16>(kStagePaletteY + 1u)));
    set_rgb(poly, 0x08u, 255u, 255u, 255u);
    set_rgb(poly, 0x14u, 255u, 255u, 255u);
    set_rgb(poly, 0x20u, 255u, 255u, 255u);
    set_rgb(poly, 0x2Cu, 255u, 255u, 255u);
    set_xy(poly, 0x0Cu, x, y);
    set_xy(poly, 0x18u, static_cast<i16>(x + tile_w), y);
    set_xy(poly, 0x24u, x, static_cast<i16>(y + tile_h));
    set_xy(poly, 0x30u, static_cast<i16>(x + tile_w), static_cast<i16>(y + tile_h));
    poly[0x10u] = 0u;
    poly[0x11u] = 0u;
    poly[0x1Cu] = w;
    poly[0x1Du] = 0u;
    poly[0x28u] = 0u;
    poly[0x29u] = h;
    poly[0x34u] = w;
    poly[0x35u] = h;
    set_semi_trans(poly, true);
    add_prim(ops, kGfxLayerUi, kPrimSizePolyGt4);

    emit_draw_mode_with_rect(ops, 0, 0, 256, 256, area_tpage);

    const auto right = static_cast<i16>(x + w);
    const auto bottom = static_cast<i16>(y + h);
    u8* const line = *ops.cursor;
    ops.set_line_f4(line);
    set_rgb(line, kPrimRgbOffset, 200u, 200u, 200u);
    set_xy(line, 0x0Cu, static_cast<i16>(x - 1), static_cast<i16>(y - 1));
    set_xy(line, 0x10u, static_cast<i16>(right + 1), static_cast<i16>(y - 1));
    set_xy(line, 0x14u, static_cast<i16>(right + 1), static_cast<i16>(bottom + 1));
    set_xy(line, 0x18u, static_cast<i16>(x - 1), static_cast<i16>(bottom + 1));
    add_prim(ops, kGfxLayerUi, kPrimSizeLineF4);

    window_draw_line(ops, static_cast<i16>(x - 1), static_cast<i16>(y - 1), static_cast<i16>(x - 1),
                     static_cast<i16>(bottom + 1), 200u);
    window_draw_line(ops, static_cast<i16>(x - 2), y, static_cast<i16>(x - 2), bottom, 140u);
    window_draw_line(ops, static_cast<i16>(right + 2), y, static_cast<i16>(right + 2), bottom, 140u);
    window_draw_line(ops, x, static_cast<i16>(y - 2), right, static_cast<i16>(y - 2), 140u);
    window_draw_line(ops, x, static_cast<i16>(bottom + 2), right, static_cast<i16>(bottom + 2), 140u);
}

} // namespace bof3::gfx_ui_ops
