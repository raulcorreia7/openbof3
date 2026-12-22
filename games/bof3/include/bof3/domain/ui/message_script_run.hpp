#pragma once

#include <bof3/domain/ui/choice_motion.hpp>
#include <bof3/domain/ui/memory_layout.hpp>

namespace bof3::domain::ui {

struct MessageRunContext {
    u8* msg = nullptr;
    const u8* text_vars = nullptr;
    const u8* char_names = nullptr;
    u8 leader_char_id = 0u;
    const u8* char_slot = nullptr;
    const u8* (*resolve_link)(u8 index) = nullptr;
    const ChoiceMotionEntry* choice_motions = nullptr;
    const u8* speed_delays = nullptr;
    u8 message_speed = 0u;
    u16 pad_held = 0u;
    u16 speed_up_mask = 0u;
    void (*play_se)(i32 id) = nullptr;
};

[[nodiscard]] inline bool is_script_sub_op(u8 op) noexcept {
    return op == gfx_ui_ops::kStringVar || op == gfx_ui_ops::kStringGoto || op == gfx_ui_ops::kStringInsert ||
           op == gfx_ui_ops::kStringLink;
}

[[nodiscard]] inline bool is_script_branch_op(u8 op) noexcept {
    return op == gfx_ui_ops::kStringEnd || op == kStringBoxEnd || op == kStringGap || op == kStringPage ||
           op == kStringChoice;
}

[[nodiscard]] inline bool is_script_noop_op(u8 op) noexcept {
    return op == gfx_ui_ops::kStringNewline || op == gfx_ui_ops::kStringNoColor || op == gfx_ui_ops::kStringNop ||
           op == kStringOffset || op == kStringCursor;
}

inline void enter_run_substream(u8* msg, const u8* return_cursor, const u8* target, u8 max_len) noexcept {
    const u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags | kFlagTimerActive));
    write_at<const u8*>(msg, kMsgReturnCursorOffset, return_cursor);
    msg[kMsgReturnCountOffset] = static_cast<u8>(max_len + 1u);
    write_at<const u8*>(msg, kMsgCursorOffset, target);
}

inline bool run_script_sub(const MessageRunContext& ctx, u8 op) {
    u8* const msg = ctx.msg;
    const auto* cursor = read_at<const u8*>(msg, kMsgCursorOffset);
    if (op == gfx_ui_ops::kStringVar) {
        ++cursor;
        const auto* target = (ctx.text_vars - 1) + (static_cast<usize>(*cursor) << gfx_ui_ops::kTextVariableShift);
        enter_run_substream(msg, cursor, target, gfx_ui_ops::kTextVariableLength);
        return false;
    }
    if (op == gfx_ui_ops::kStringGoto) {
        const auto slot = static_cast<usize>(ctx.char_slot[ctx.leader_char_id]);
        enter_run_substream(msg, cursor, ctx.char_names + slot * gfx_ui_ops::kPartyRecordStride,
                            gfx_ui_ops::kCharNameLength);
        return false;
    }
    if (op == gfx_ui_ops::kStringInsert) {
        ++cursor;
        enter_run_substream(msg, cursor, ctx.char_names + static_cast<usize>(*cursor) * gfx_ui_ops::kPartyRecordStride,
                            gfx_ui_ops::kCharNameLength);
        return false;
    }
    if (op == gfx_ui_ops::kStringLink) {
        ++cursor;
        const u8 idx = *cursor;
        const auto* base = ctx.resolve_link(0u);
        const auto off = read_at<u16>(cursor, static_cast<usize>(idx) * 2u);
        enter_run_substream(msg, cursor, base + off, gfx_ui_ops::kTextLinkMaxLength);
        return true;
    }
    return true;
}

inline bool run_script_branch(const MessageRunContext& ctx, u8 op) {
    u8* const msg = ctx.msg;
    const u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    const auto* cursor = read_at<const u8*>(msg, kMsgCursorOffset);
    if (op == gfx_ui_ops::kStringEnd) {
        if ((flags & kFlagTimerActive) != 0u) {
            write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags & ~kFlagTimerActive));
            write_at<const u8*>(msg, kMsgCursorOffset, read_at<const u8*>(msg, kMsgReturnCursorOffset));
            return true;
        }
        msg[kMsgStateOffset] = static_cast<u8>(MessageStateKind::End);
        return false;
    }
    if (op == kStringBoxEnd) {
        write_at<const u8*>(msg, kMsgCursorOffset, cursor + 1);
        msg[kMsgCountOffset] = cursor[1];
        msg[kMsgStateOffset] = static_cast<u8>(MessageStateKind::BoxEnd);
        return false;
    }
    if (op == kStringGap) {
        msg[kMsgStateOffset] = static_cast<u8>(MessageStateKind::WaitTimer);
        msg[kMsgCountOffset] = static_cast<u8>(msg[kMsgCountOffset] + 8u);
        return false;
    }
    if (op == kStringPage) {
        msg[kMsgStateOffset] = static_cast<u8>(MessageStateKind::Page);
        return false;
    }
    if (op == kStringChoice) {
        const u8 count = cursor[1];
        const u8 pack = cursor[3];
        write_at<const u8*>(msg, kMsgCursorOffset, cursor + 3);
        msg[kMsgStepIdOffset] = count;
        msg[kMsgWinPanelIndexOffset] = static_cast<u8>(pack >> 4);
        msg[kMsgWinLastRowOffset] = static_cast<u8>((pack & 0x0Fu) - 1u);
        const auto next_state = ((pack >> 4) == 0u) ? MessageStateKind::ScrollChoice : MessageStateKind::Choice;
        msg[kMsgStateOffset] = static_cast<u8>(next_state);
        return false;
    }
    return true;
}

inline bool step_script_char(const MessageRunContext& ctx, u8 op) {
    u8* const msg = ctx.msg;
    if (op == gfx_ui_ops::kStringSkip || op == gfx_ui_ops::kStringSkipAlt || op == gfx_ui_ops::kStringNum) {
        write_at<const u8*>(msg, kMsgCursorOffset, read_at<const u8*>(msg, kMsgCursorOffset) + 1);
    }
    const u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    bool keep_loop = true;
    if ((flags & kFlagNoInputWait) == 0u) {
        const usize speed_idx =
            ((ctx.pad_held & ctx.speed_up_mask) != 0u) ? ctx.message_speed : (ctx.message_speed + 1u);
        u8 delay = ctx.speed_delays[speed_idx];
        if ((flags & kFlagForceStep) != 0u) {
            delay = 3u;
        }
        msg[kMsgCountOffset] = delay;
        const auto next_state = (delay == 0u) ? MessageStateKind::RunScript : MessageStateKind::WaitTimer;
        msg[kMsgStateOffset] = static_cast<u8>(next_state);
        keep_loop = false;
    }
    msg[kMsgIndexOffset] = static_cast<u8>(msg[kMsgIndexOffset] + 1u);
    return keep_loop;
}

inline void tick_script_return(u8* msg) noexcept {
    const u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    if ((flags & kFlagTimerActive) == 0u) {
        return;
    }
    msg[kMsgReturnCountOffset] = static_cast<u8>(msg[kMsgReturnCountOffset] - 1u);
    if (msg[kMsgReturnCountOffset] == 0u) {
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags & ~kFlagTimerActive));
        write_at<const u8*>(msg, kMsgCursorOffset, read_at<const u8*>(msg, kMsgReturnCursorOffset) + 1);
    }
}

inline bool dispatch_script_op(const MessageRunContext& ctx, u8 op) {
    u8* const msg = ctx.msg;
    if (op == kStringSe) {
        const auto* c = read_at<const u8*>(msg, kMsgCursorOffset) + 1;
        write_at<const u8*>(msg, kMsgCursorOffset, c);
        ctx.play_se(static_cast<i32>((kSndBankArea << 8) | *c));
        return true;
    }
    if (op == gfx_ui_ops::kStringColor || op == kStringBox) {
        write_at<const u8*>(msg, kMsgCursorOffset, read_at<const u8*>(msg, kMsgCursorOffset) + 1);
        return true;
    }
    if (op == kStringStyle) {
        const auto* c = read_at<const u8*>(msg, kMsgCursorOffset) + 1;
        write_at<const u8*>(msg, kMsgCursorOffset, c);
        const ChoiceMotionEntry& entry = ctx.choice_motions[*c];
        msg[kMsgChoiceStepOffset] = 0u;
        msg[kMsgStepOffset] = 0u;
        msg[kMsgChoiceModeOffset] = entry.mode;
        write_at<u16>(msg, kMsgChoiceTimerOffset, entry.timer);
        write_at<i16>(msg, kMsgCueCounterOffset, entry.scroll_delta);
        return true;
    }
    if (op == kStringStyleAlt || op == kStringWait) {
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) ^ kFlagNoInputWait));
        return true;
    }
    if (is_script_sub_op(op)) return run_script_sub(ctx, op);
    if (is_script_branch_op(op)) return run_script_branch(ctx, op);
    return is_script_noop_op(op) ? true : step_script_char(ctx, op);
}

inline void run_message_script(const MessageRunContext& ctx) {
    u8* const msg = ctx.msg;
    bool loop = true;
    do {
        tick_script_return(msg);
        loop = dispatch_script_op(ctx, *read_at<const u8*>(msg, kMsgCursorOffset));
        if ((read_at<u16>(msg, kMsgFlagsOffset) & kFlagNoInputWait) != 0u) {
            loop = true;
        }
        write_at<const u8*>(msg, kMsgCursorOffset, read_at<const u8*>(msg, kMsgCursorOffset) + 1);
    } while (loop);
}

} // namespace bof3::domain::ui
