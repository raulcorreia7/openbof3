#pragma once

#include <bof3/domain/ui/gfx_primitives.hpp>
#include <bof3/types.hpp>

namespace bof3::gfx_ui_ops {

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

[[nodiscard]] constexpr bool is_text_control_op(u8 op) noexcept {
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
