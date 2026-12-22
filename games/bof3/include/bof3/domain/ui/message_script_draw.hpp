#pragma once

#include <bof3/domain/ui/choice_motion.hpp>
#include <bof3/domain/ui/memory_layout.hpp>

namespace bof3::domain::ui {

struct MessageDrawContext {
    u8* msg = nullptr;
    const u8* text_vars = nullptr;
    const u8* char_names = nullptr;
    u8 leader_char_id = 0u;
    const u8* char_slot = nullptr;
    const u8* (*resolve_link)(u8 index) = nullptr;
    void (*draw_glyph)(i32 color, const u8* text) = nullptr;
    void (*draw_text)(i32 x, i32 y, i32 color, i32 max_len, const u8* text) = nullptr;
};

struct DrawScriptCursor {
    const u8* ptr = nullptr;
    const u8* saved = nullptr;
    u8 flags = 0u;
    u8 count = 0u;
    u8 color = gfx_ui_ops::kTextNormal;
    u8 drawn = 0u;
};

inline void enter_draw_substream(DrawScriptCursor& st, const u8* target, u8 max_len, bool advance_first) noexcept {
    st.flags |= gfx_ui_ops::kTextStreamInSub;
    if (advance_first) {
        ++st.ptr;
    }
    st.saved = st.ptr;
    st.count = static_cast<u8>(max_len + 1u);
    st.ptr = target;
}

[[nodiscard]] inline bool is_draw_ignored_op(u8 op) noexcept {
    return op == gfx_ui_ops::kStringEnd || op == kStringPage || op == gfx_ui_ops::kStringNop || op == kStringGap ||
           op == kStringStyleAlt || op == kStringWait || op == kStringBoxEnd;
}

inline bool apply_draw_substream_op(const MessageDrawContext& ctx, DrawScriptCursor& st, u8 op) {
    if (op == gfx_ui_ops::kStringGoto) {
        const auto slot = static_cast<usize>(ctx.char_slot[ctx.leader_char_id]);
        enter_draw_substream(st, ctx.char_names + slot * gfx_ui_ops::kPartyRecordStride, gfx_ui_ops::kCharNameLength,
                             false);
        return true;
    }
    if (op == gfx_ui_ops::kStringVar) {
        const auto* next = st.ptr + 1;
        const auto* target = (ctx.text_vars - 1) + (static_cast<usize>(*next) << gfx_ui_ops::kTextVariableShift);
        enter_draw_substream(st, target, gfx_ui_ops::kTextVariableLength, true);
        return true;
    }
    if (op == gfx_ui_ops::kStringInsert) {
        const auto* next = st.ptr + 1;
        const auto* target = ctx.char_names + static_cast<usize>(*next) * gfx_ui_ops::kPartyRecordStride;
        enter_draw_substream(st, target, gfx_ui_ops::kCharNameLength, true);
        return true;
    }
    if (op == gfx_ui_ops::kStringLink) {
        const auto* next = st.ptr + 1;
        enter_draw_substream(st, ctx.resolve_link(*next), gfx_ui_ops::kTextLinkMaxLength, true);
        return true;
    }
    return false;
}

inline bool apply_draw_control(const MessageDrawContext& ctx, DrawScriptCursor& st, u8 op) {
    if (apply_draw_substream_op(ctx, st, op)) {
        return true;
    }
    if (op == kStringSe || op == kStringBox || op == kStringStyle || op == kStringChoice) {
        ++st.ptr;
        return true;
    }
    if (op == gfx_ui_ops::kStringEnd && (st.flags & gfx_ui_ops::kTextStreamInSub) != 0u) {
        st.ptr = st.saved++;
        st.flags = static_cast<u8>(st.flags & ~gfx_ui_ops::kTextStreamInSub);
        return true;
    }
    if (op == gfx_ui_ops::kStringNewline) {
        write_at<u16>(ctx.msg, kMsgTextXOffset, read_at<u16>(ctx.msg, kMsgOriginXOffset));
        const auto next_y = static_cast<u16>(read_at<u16>(ctx.msg, kMsgTextYOffset) + kTextDialogueLineHeight);
        write_at<u16>(ctx.msg, kMsgTextYOffset, next_y);
        return true;
    }
    if (op == gfx_ui_ops::kStringColor) {
        st.color = *++st.ptr;
        return true;
    }
    if (op == gfx_ui_ops::kStringNoColor) {
        st.color = gfx_ui_ops::kTextNormal;
        return true;
    }
    return false;
}

inline void draw_script_glyph(const MessageDrawContext& ctx, DrawScriptCursor& st, u8 op) {
    if (op == kStringBackspace && read_at<u16>(ctx.msg, kMsgTextXOffset) == read_at<u16>(ctx.msg, kMsgOriginXOffset)) {
        const auto prev_x = static_cast<u16>(read_at<u16>(ctx.msg, kMsgTextXOffset) - gfx_ui_ops::kTextGlyphWidth);
        write_at<u16>(ctx.msg, kMsgTextXOffset, prev_x);
    }
    const u8 phase = ctx.msg[kMsgPhaseOffset];
    const i32 color = (st.color + static_cast<i32>(phase) * 16) & 0xFF;
    if ((st.flags & kTextStreamAnimated) != 0u) {
        const auto state_flags = read_at<u16>(ctx.msg, kMsgFlagsOffset);
        if ((state_flags & kFlagRequestPending) != 0u) {
            ctx.draw_glyph(st.color, st.ptr);
        } else {
            const auto gx = static_cast<i32>(read_at<i16>(ctx.msg, kMsgTextXOffset)) +
                            static_cast<i32>(static_cast<i8>(ctx.msg[kMsgChoiceBobOffset]));
            const auto gy = static_cast<i32>(read_at<i16>(ctx.msg, kMsgTextYOffset)) +
                            static_cast<i32>(static_cast<i8>(ctx.msg[kMsgChoiceBlinkOffset]));
            ctx.draw_text(gx, gy, color, 1, st.ptr);
        }
    } else {
        ctx.draw_text(read_at<i16>(ctx.msg, kMsgTextXOffset), read_at<i16>(ctx.msg, kMsgTextYOffset), color, 1, st.ptr);
    }
    if (op == gfx_ui_ops::kStringSkip || op == gfx_ui_ops::kStringSkipAlt || op == gfx_ui_ops::kStringNum) {
        ++st.ptr;
    }
    ++st.drawn;
    const auto next_x = static_cast<u16>(read_at<u16>(ctx.msg, kMsgTextXOffset) + gfx_ui_ops::kTextGlyphWidth);
    write_at<u16>(ctx.msg, kMsgTextXOffset, next_x);
}

inline void step_draw_cursor(const MessageDrawContext& ctx, DrawScriptCursor& st) {
    if ((st.flags & gfx_ui_ops::kTextStreamInSub) != 0u && --st.count == 0u) {
        st.ptr = st.saved + 1;
        st.flags = static_cast<u8>(st.flags & ~gfx_ui_ops::kTextStreamInSub);
    }
    const u8 op = *st.ptr;
    if (!apply_draw_control(ctx, st, op)) {
        if (op == kStringOffset) {
            st.flags |= kTextStreamAnimated;
        } else if (op == kStringCursor) {
            st.flags = static_cast<u8>(st.flags & ~kTextStreamAnimated);
        } else if (!is_draw_ignored_op(op)) {
            draw_script_glyph(ctx, st, op);
        }
    }
    ++st.ptr;
}

inline void draw_message_script(const MessageDrawContext& ctx) {
    write_at<u16>(ctx.msg, kMsgTextXOffset, read_at<u16>(ctx.msg, kMsgOriginXOffset));
    write_at<u16>(ctx.msg, kMsgTextYOffset, read_at<u16>(ctx.msg, kMsgOriginYOffset));
    if (ctx.msg[kMsgIndexOffset] == 0u) {
        return;
    }
    DrawScriptCursor st{.ptr = read_at<const u8*>(ctx.msg, kMsgEntryOffset)};
    do {
        step_draw_cursor(ctx, st);
    } while (ctx.msg[kMsgIndexOffset] != st.drawn);
}

} // namespace bof3::domain::ui
