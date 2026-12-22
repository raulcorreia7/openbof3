#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::gfx_ui_ops {

// Verified LP64 PSX primitive sizes and field offsets (P_TAG = 8-byte ptr + len/code).
inline constexpr usize kPrimTagCodeOffset = 0x0Bu;
inline constexpr usize kPrimRgbOffset = 0x08u;
inline constexpr usize kPrimSizeRect = 0x08u;
inline constexpr usize kPrimSizeDrMode = 0x10u;
inline constexpr usize kPrimSizeTile = 0x14u;
inline constexpr usize kPrimSizeLineF2 = 0x14u;
inline constexpr usize kPrimSizeLineF4 = 0x20u;
inline constexpr usize kPrimSizeSprt = 0x18u;
inline constexpr usize kPrimSizeSprt8 = 0x14u;
inline constexpr usize kPrimSizePolyF4 = 0x1Cu;
inline constexpr usize kPrimSizePolyFt4 = 0x2Cu;
inline constexpr usize kPrimSizePolyGt4 = 0x38u;

inline constexpr u32 kPrimArenaBase = 0x80028FCCu;
inline constexpr u32 kPrimBufferStride = 0x9000u;
inline constexpr u32 kGfxLayerTop = 0u;
inline constexpr u32 kGfxLayerUi = 1u;

inline constexpr u16 kTpageDepth4Bit = 0u;
inline constexpr u16 kTpageAbrHalf = 0u;
inline constexpr u16 kTpageAbrAdd = 1u;
inline constexpr u16 kFontTpageX = 960u;
inline constexpr u16 kFontTpageY = 0u;
inline constexpr u16 kAreaTpageX = 320u;
inline constexpr u16 kStagePaletteY = 480u;
inline constexpr i16 kUiTexwinY = 240;

inline constexpr u8 kTextNormal = 0u;
inline constexpr u8 kTextFontFirstChar = 0x30u;
inline constexpr u8 kTextFontCols = 0x1Fu;
inline constexpr u8 kTextGlyphWidth = 8u;
inline constexpr u8 kTextGlyphHeight = 12u;
inline constexpr u8 kTextFontVOffset = 0x48u;
inline constexpr u8 kTextPaletteColorMask = 0x0Fu;
inline constexpr u8 kTextChoiceLineHeight = 13u;
inline constexpr u8 kTextVariableLength = 0x20u;
inline constexpr u8 kTextVariableShift = 5u;
inline constexpr u8 kCharNameLength = 5u;
inline constexpr usize kPartyRecordStride = 0xA4u;
inline constexpr u8 kTextLinkMaxLength = 0x10u;

inline constexpr u8 kStringEnd = 0x00u;
inline constexpr u8 kStringNewline = 0x01u;
inline constexpr u8 kStringGoto = 0x03u;
inline constexpr u8 kStringInsert = 0x04u;
inline constexpr u8 kStringColor = 0x05u;
inline constexpr u8 kStringNoColor = 0x06u;
inline constexpr u8 kStringVar = 0x07u;
inline constexpr u8 kStringLink = 0x08u;
inline constexpr u8 kStringNop = 0x09u;
inline constexpr u8 kStringSkip = 0x12u;
inline constexpr u8 kStringSkipAlt = 0x13u;
inline constexpr u8 kStringNum = 0x15u;
inline constexpr u8 kStringSpace = 0xFFu;
inline constexpr u8 kTextStreamInSub = 0x01u;

inline constexpr usize kLzssRingSize = 512u;
inline constexpr usize kLzssMaxMatch = 18u;
inline constexpr usize kLzssRingStart = kLzssRingSize - kLzssMaxMatch;
inline constexpr usize kLzssRingMask = kLzssRingSize - 1u;

// MessageWindowBlock offsets relative to g_UIMessagePhase (MessageState + 0x28).
inline constexpr usize kMsgBlockRowOffsetIndex = 0x00u;
inline constexpr usize kMsgBlockTextX = 0x04u;
inline constexpr usize kMsgBlockTextY = 0x06u;
inline constexpr usize kMsgBlockCueCounter = 0x10u;

template <typename T> inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(base + offset), sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&value), sizeof(T));
}

constexpr u16 make_tpage(u16 tp, u16 abr, u16 x, u16 y) noexcept {
    return static_cast<u16>(((tp & 3u) << 7) | ((abr & 3u) << 5) | ((y & 0x100u) >> 4) | ((x & 0x3FFu) >> 6) |
                            ((y & 0x200u) << 2));
}

constexpr u16 make_clut(u16 x, u16 y) noexcept {
    return static_cast<u16>((static_cast<u32>(y) << 6) | ((static_cast<u32>(x) >> 4) & 0x3Fu));
}

inline void set_semi_trans(u8* prim, bool enable) noexcept {
    auto code = read_at<u8>(prim, kPrimTagCodeOffset);
    code = enable ? static_cast<u8>(code | 0x02u) : static_cast<u8>(code & ~0x02u);
    write_at<u8>(prim, kPrimTagCodeOffset, code);
}

inline void set_rgb(u8* prim, usize offset, u8 r, u8 g, u8 b) noexcept {
    prim[offset] = r;
    prim[offset + 1u] = g;
    prim[offset + 2u] = b;
}

inline void set_xy(u8* prim, usize offset, i16 x, i16 y) noexcept {
    write_at<i16>(prim, offset, x);
    write_at<i16>(prim, offset + 2u, y);
}

struct Rect16 {
    i16 x{};
    i16 y{};
    i16 w{};
    i16 h{};
};

struct PrimOps {
    u8** cursor = nullptr;
    u8* arena_end = nullptr;
    u8** ot_heads = nullptr;
    void (*cat_prim)(void* ot, void* prim) = nullptr;
    void (*add_draw_mode)(i32 tpage) = nullptr;
    void (*add_layer_draw_mode)(u32 layer, i32 tpage) = nullptr;
    void (*set_line_f2)(void* prim) = nullptr;
    void (*set_line_f4)(void* prim) = nullptr;
    void (*set_poly_f4)(void* prim) = nullptr;
    void (*set_poly_ft4)(void* prim) = nullptr;
    void (*set_poly_gt4)(void* prim) = nullptr;
    void (*set_sprt)(void* prim) = nullptr;
    void (*set_tile)(void* prim) = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, const Rect16* tw) = nullptr;
    void (*clear_image)(const Rect16* rect, u8 r, u8 g, u8 b) = nullptr;
    void (*load_image)(const Rect16* rect, u32* data) = nullptr;
};

inline void add_prim(const PrimOps& ops, u32 ot_index, usize prim_size) {
    u8* const prim = *ops.cursor;
    const auto size = static_cast<u8>(prim_size);
    if (prim + size < ops.arena_end) {
        const u32 idx = ot_index & 0xFFu;
        ops.cat_prim(ops.ot_heads[idx], prim);
        ops.ot_heads[idx] = prim;
        *ops.cursor = prim + size;
    }
}

inline void clear_rect(const PrimOps& ops, i16 x, i16 y, i16 width, i16 height) {
    const Rect16 rect{x, y, width, height};
    ops.clear_image(&rect, 0u, 0u, 0u);
}

inline void draw_line(const PrimOps& ops, i16 x0, i16 y0, i16 x1, i16 y1, u8 r, u8 g, u8 b, i32 blend) {
    const auto tpage = static_cast<i32>(make_tpage(kTpageDepth4Bit, static_cast<u16>(blend), 896u, 256u));
    ops.add_draw_mode(tpage);
    u8* const line = *ops.cursor;
    ops.set_line_f2(line);
    set_xy(line, 0x0Cu, x0, y0);
    set_xy(line, 0x10u, x1, y1);
    set_rgb(line, kPrimRgbOffset, r, g, b);
    set_semi_trans(line, true);
    add_prim(ops, kGfxLayerUi, kPrimSizeLineF2);
}

inline void expand_rgb555(const PrimOps& ops, u8** upload_cursor, const u32* pixels, Rect16 rect) {
    const i32 count = static_cast<i32>(rect.w) * static_cast<i32>(rect.h) * 2;
    u8* dest = *upload_cursor;
    i32 remaining = count;
    while (remaining > 0) {
        u32 color = *pixels++;
        for (i32 i = 0; i < 6; ++i) {
            dest[i] = static_cast<u8>(color & 0x1Fu);
            color >>= (i == 2) ? 6u : 5u;
        }
        dest += 6;
        remaining -= 6;
    }
    ops.load_image(&rect, reinterpret_cast<u32*>(*upload_cursor));
    const i32 aligned = (count & 3) ? (count + (4 - (count % 4))) : count;
    *upload_cursor += aligned;
}

inline void decode_lzss(const PrimOps& ops, u8** upload_cursor, u8* ring, const u32* packed, Rect16 rect) {
    const auto* src = reinterpret_cast<const u8*>(packed + 1);
    u8* dest = *upload_cursor;
    const u32 count = static_cast<u32>(rect.w * rect.h * 2);
    std::memset(ring, 0, kLzssRingStart);
    usize ring_pos = kLzssRingStart;
    u32 written = 0u;
    u16 flags = 0u;
    while (written < count) {
        flags = static_cast<u16>(flags >> 1);
        if ((flags & 0x100u) == 0u) {
            flags = static_cast<u16>(*src++ | 0xFF00u);
        }
        if ((flags & 1u) != 0u) {
            const u8 byte = *src++;
            ++written;
            *dest++ = byte;
            ring[ring_pos] = byte;
            ring_pos = (ring_pos + 1u) & kLzssRingMask;
        } else {
            usize idx = *src++;
            const usize meta = *src++;
            idx |= (meta & 0xF0u) << 4;
            const usize copy_len = (meta & 0x0Fu) + 2u;
            for (usize k = 0; k <= copy_len; ++k) {
                ++written;
                const u8 byte = ring[(idx + k) & kLzssRingMask];
                *dest++ = byte;
                ring[ring_pos] = byte;
                ring_pos = (ring_pos + 1u) & kLzssRingMask;
            }
        }
    }
    ops.load_image(&rect, reinterpret_cast<u32*>(*upload_cursor));
    const u32 aligned = (count & 3u) ? (count + (4u - (count % 4u))) : count;
    *upload_cursor += aligned;
}

inline void update_transfer_queue(const PrimOps& ops, u8* transfer_count, const u16* dest_params, u8* const* sources,
                                  u8** upload_cursor, u8* ring) {
    const u8 count = *transfer_count;
    for (u8 i = 0; i < count; ++i) {
        const auto* record = reinterpret_cast<const u16*>(sources[i]);
        const Rect16 rect{static_cast<i16>(dest_params[i]), static_cast<i16>(dest_params[20u + i]),
                          static_cast<i16>(record[0]), static_cast<i16>(record[1])};
        const auto type = read_at<i32>(reinterpret_cast<const u8*>(record + 2), 0u);
        auto* payload = const_cast<u32*>(reinterpret_cast<const u32*>(record + 4));
        if (type == 1) {
            expand_rgb555(ops, upload_cursor, payload, rect);
        } else if (type == 2) {
            decode_lzss(ops, upload_cursor, ring, payload, rect);
        } else {
            ops.load_image(&rect, payload);
        }
    }
    *transfer_count = 0u;
}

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

inline void text_draw_glyph(const PrimOps& ops, u8* msg_phase, const u8* row_offsets, i32 color, const u8* text) {
    ops.add_draw_mode(static_cast<i32>(make_tpage(kTpageDepth4Bit, kTpageAbrAdd, kFontTpageX, 1u) & 0xFFFFu));
    u8* const glyph = *ops.cursor;
    const auto index = static_cast<u16>(color & kTextPaletteColorMask);
    write_at<u16>(glyph, 0x12u, make_clut(static_cast<u16>(index * 16u), kStagePaletteY));
    const auto cue = read_at<u16>(msg_phase, kMsgBlockCueCounter);
    const i32 width = (cue < 9u) ? 8 : 7;
    const i32 height = (cue < 9u) ? 12 : 11;
    if (*text != kStringSpace) {
        const i32 gidx = static_cast<i32>(*text) - static_cast<i32>(kTextFontFirstChar);
        const auto u = static_cast<i8>((gidx % static_cast<i32>(kTextFontCols)) * kTextGlyphWidth);
        const auto v = static_cast<i8>((gidx / static_cast<i32>(kTextFontCols)) * kTextGlyphHeight + kTextFontVOffset);
        const i32 row_off = row_offsets[msg_phase[kMsgBlockRowOffsetIndex]];
        const auto gx = read_at<i16>(msg_phase, kMsgBlockTextX);
        const auto gy = read_at<i16>(msg_phase, kMsgBlockTextY);
        const auto right = static_cast<i16>(static_cast<u16>(cue + static_cast<u16>(gx + 8)));
        const i32 cut = ((((static_cast<i32>(static_cast<i16>(cue)) << 4) + 192) / 12) * row_off) >> 4;
        const auto bottom = static_cast<i16>(gy + static_cast<i16>(static_cast<u16>(cue + 12u) - cut));
        write_at<u16>(glyph, 0x1Au, make_tpage(kTpageDepth4Bit, kTpageAbrAdd, kFontTpageX, kFontTpageY));
        glyph[0x10u] = static_cast<u8>(u);
        glyph[0x11u] = static_cast<u8>(v);
        glyph[0x18u] = static_cast<u8>(u + width);
        glyph[0x19u] = static_cast<u8>(v);
        glyph[0x20u] = static_cast<u8>(u);
        glyph[0x21u] = static_cast<u8>(v + (height - row_off));
        glyph[0x28u] = static_cast<u8>(u + width);
        glyph[0x29u] = static_cast<u8>(v + (height - row_off));
        set_rgb(glyph, kPrimRgbOffset, 128u, 128u, 128u);
        set_xy(glyph, 0x0Cu, gx, gy);
        set_xy(glyph, 0x14u, right, gy);
        set_xy(glyph, 0x1Cu, gx, bottom);
        set_xy(glyph, 0x24u, right, bottom);
        ops.set_poly_ft4(glyph);
        set_semi_trans(glyph, true);
        add_prim(ops, kGfxLayerUi, kPrimSizePolyFt4);
    }
    const auto next_x = static_cast<u16>(read_at<u16>(msg_phase, kMsgBlockTextX) + cue);
    write_at<u16>(msg_phase, kMsgBlockTextX, next_x);
}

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

inline void emit_draw_mode_with_rect(const PrimOps& ops, i16 rx, i16 ry, i16 rw, i16 rh, i32 tpage) {
    Rect16 rect{rx, ry, rw, rh};
    std::memcpy(*ops.cursor, &rect, sizeof(rect));
    *ops.cursor += kPrimSizeRect;
    ops.set_draw_mode(*ops.cursor, 0, 0, tpage, reinterpret_cast<const Rect16*>(*ops.cursor - kPrimSizeRect));
    add_prim(ops, kGfxLayerUi, kPrimSizeDrMode);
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

struct TextDrawContext {
    const u8* text_vars = nullptr;
    const u8* leader_name = nullptr;
    const u8* char_names = nullptr;
    const u8* (*resolve_link)(u8 index) = nullptr;
    void (*draw_text)(i32 x, i32 y, i32 color, i32 max_len, const u8* text) = nullptr;
};

struct TextStreamCursor {
    const u8* p = nullptr;
    const u8* saved = nullptr;
    i32 left = 0;
    i32 column = 0;
    i32 row = 0;
    u8 flags = 0u;
    u8 count = 0u;
    u8 color = kTextNormal;
};

inline void text_draw_at_control(const TextDrawContext& ctx, TextStreamCursor& st, u8 op) {
    if (op == kStringNewline) {
        st.column = st.left;
        st.row += kTextChoiceLineHeight;
    } else if (op == kStringVar) {
        st.flags |= kTextStreamInSub;
        ++st.p;
        st.saved = st.p;
        st.count = kTextVariableLength;
        st.p = (ctx.text_vars - 1) + (static_cast<usize>(*st.p) << kTextVariableShift);
    } else if (op == kStringGoto) {
        st.flags |= kTextStreamInSub;
        st.saved = st.p;
        st.p = ctx.leader_name - 1;
        st.count = kCharNameLength;
    } else if (op == kStringInsert) {
        st.flags |= kTextStreamInSub;
        ++st.p;
        st.saved = st.p;
        st.count = kCharNameLength;
        st.p = ctx.char_names + static_cast<usize>(*st.p) * kPartyRecordStride;
    } else if (op == kStringColor) {
        ++st.p;
        st.color = *st.p;
    } else if (op == kStringNoColor) {
        st.color = kTextNormal;
    } else if (op == kStringLink) {
        st.flags |= kTextStreamInSub;
        ++st.p;
        st.saved = st.p;
        st.count = kTextLinkMaxLength;
        st.p = ctx.resolve_link(*st.p);
    }
}

inline bool is_text_control_op(u8 op) noexcept {
    return op == kStringNewline || op == kStringVar || op == kStringGoto || op == kStringInsert || op == kStringColor ||
           op == kStringNoColor || op == kStringLink;
}

inline void text_draw_at_glyph(const TextDrawContext& ctx, TextStreamCursor& st, u8 op) {
    ctx.draw_text(st.column, st.row, st.color, 1, st.p);
    if (op == kStringSkip || op == kStringSkipAlt || op == kStringNum) {
        ++st.p;
    }
    if ((st.flags & kTextStreamInSub) != 0u && --st.count == 0u) {
        st.p = st.saved;
        st.flags = static_cast<u8>(st.flags & ~kTextStreamInSub);
    }
    st.column += kTextGlyphWidth;
}

inline const u8* text_draw_at(const TextDrawContext& ctx, i32 x, i32 y, const u8* text) {
    TextStreamCursor st{.p = text, .left = x, .column = x, .row = y};
    for (;;) {
        const u8 op = *st.p;
        if (op == kStringEnd) {
            if ((st.flags & kTextStreamInSub) == 0u) {
                return st.p + 1;
            }
            st.flags = static_cast<u8>(st.flags & ~kTextStreamInSub);
            st.p = st.saved++;
        } else if (is_text_control_op(op)) {
            text_draw_at_control(ctx, st, op);
        } else if (op != kStringNop) {
            text_draw_at_glyph(ctx, st, op);
        }
        ++st.p;
    }
}

} // namespace bof3::gfx_ui_ops
