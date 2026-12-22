#pragma once

#include <bof3/domain/ui/gfx_primitives.hpp>
#include <bof3/types.hpp>

namespace bof3::gfx_ui_ops {

inline void cursor_draw(const PrimOps& ops, u16 x, u16 y) {
    ops.add_layer_draw_mode(kGfxLayerTop,
                            static_cast<i32>(make_tpage(kTpageDepth4Bit, kTpageAbrHalf, kFontTpageX, kFontTpageY)));
    u8* const sprite = *ops.cursor;
    ops.set_sprt(sprite);
    set_xy(sprite, 0x0Cu, static_cast<i16>(x - 22u), static_cast<i16>(y + 2u));
    sprite[0x10u] = 204u;
    sprite[0x11u] = 156u;
    write_at<i16>(sprite, 0x14u, 24);
    write_at<i16>(sprite, 0x16u, 12);
    set_rgb(sprite, kPrimRgbOffset, 128u, 128u, 128u);
    write_at<u16>(sprite, 0x12u, make_clut(32u, 480u));
    add_prim(ops, kGfxLayerTop, kPrimSizeSprt);
}

inline void message_draw_wait_marker(const PrimOps& ops, u32 frame_count, i16 x, i16 y) {
    if ((frame_count & 0x20u) == 0u) {
        return;
    }
    ops.add_draw_mode(static_cast<i32>(make_tpage(kTpageDepth4Bit, kTpageAbrAdd, kFontTpageX, kFontTpageY) & 0xFFFFu));
    u8* const prim = *ops.cursor;
    ops.set_sprt(prim);
    write_at<u16>(prim, 0x12u, make_clut(192u, kStagePaletteY));
    set_rgb(prim, kPrimRgbOffset, 128u, 128u, 128u);
    write_at<i16>(prim, 0x14u, 8);
    write_at<i16>(prim, 0x16u, 8);
    set_xy(prim, 0x0Cu, x, y);
    prim[0x10u] = 208u;
    prim[0x11u] = 248u;
    set_semi_trans(prim, true);
    add_prim(ops, kGfxLayerUi, kPrimSizeSprt);
}

inline void cursor_draw_name(const PrimOps& ops, i32 line_x, i32 line_y, i32 line_length, i32 line_mode) {
    u8* const line = *ops.cursor;
    ops.set_line_f2(line);
    const u8 color = (static_cast<u8>(line_mode) == 0u) ? 140u : 40u;
    set_rgb(line, kPrimRgbOffset, color, color, color);
    set_xy(line, 0x0Cu, static_cast<i16>(line_x), static_cast<i16>(line_y));
    set_xy(line, 0x10u, static_cast<i16>(line_x + line_length), static_cast<i16>(line_y));
    add_prim(ops, kGfxLayerUi, kPrimSizeLineF2);
}

inline void cursor_draw_box(const PrimOps& ops, u32 frame_count, i16 x, i16 y, i32 width, i32 height,
                            u8 use_frame_shade) {
    u32 shade = 0xFFu;
    if (use_frame_shade != 0u) {
        const u32 wave = (frame_count & 0x08u) ? (frame_count & 0x06u) : ((~frame_count) & 0x06u);
        shade = (wave << 5) | 0x3Fu;
    }
    ops.add_draw_mode(static_cast<i32>(make_tpage(kTpageDepth4Bit, kTpageAbrHalf, kFontTpageX, kFontTpageY)));
    u8* const prim = *ops.cursor;
    ops.set_poly_f4(prim);
    set_semi_trans(prim, true);
    set_rgb(prim, kPrimRgbOffset, static_cast<u8>(shade), static_cast<u8>(shade), 0u);
    const auto wp1 = static_cast<i16>((width & 0xFF) + 1);
    const auto hp1 = static_cast<i16>((height & 0xFF) + 1);
    set_xy(prim, 0x0Cu, x, y);
    set_xy(prim, 0x10u, static_cast<i16>(x + wp1), y);
    set_xy(prim, 0x14u, x, static_cast<i16>(y + hp1));
    set_xy(prim, 0x18u, static_cast<i16>(x + wp1), static_cast<i16>(y + hp1));
    add_prim(ops, kGfxLayerUi, kPrimSizePolyF4);
}

} // namespace bof3::gfx_ui_ops
