#pragma once

#include <bof3/gfx_ui_ops.hpp>

#include <array>
#include <cstring>
#include <utility>

namespace bof3::ui_panel_msg_ops {

using gfx_ui_ops::add_prim;
using gfx_ui_ops::make_clut;
using gfx_ui_ops::make_tpage;
using gfx_ui_ops::PrimOps;
using gfx_ui_ops::read_at;
using gfx_ui_ops::Rect16;
using gfx_ui_ops::set_rgb;
using gfx_ui_ops::set_semi_trans;
using gfx_ui_ops::set_xy;
using gfx_ui_ops::write_at;

// Verified LP64 offsets for MessageState (size 0x48).
inline constexpr usize kMsgStateOffset = 0x00u;
inline constexpr usize kMsgStepOffset = 0x01u;
inline constexpr usize kMsgChoiceModeOffset = 0x02u;
inline constexpr usize kMsgChoiceStepOffset = 0x03u;
inline constexpr usize kMsgFlagsOffset = 0x04u;
inline constexpr usize kMsgCountOffset = 0x06u;
inline constexpr usize kMsgReturnCountOffset = 0x07u;
inline constexpr usize kMsgChoiceTimerOffset = 0x0Au;
inline constexpr usize kMsgEntryOffset = 0x10u;
inline constexpr usize kMsgCursorOffset = 0x18u;
inline constexpr usize kMsgReturnCursorOffset = 0x20u;
inline constexpr usize kMsgPhaseOffset = 0x28u;
inline constexpr usize kMsgIndexOffset = 0x29u;
inline constexpr usize kMsgTextXOffset = 0x2Cu;
inline constexpr usize kMsgTextYOffset = 0x2Eu;
inline constexpr usize kMsgOriginXOffset = 0x30u;
inline constexpr usize kMsgOriginYOffset = 0x32u;
inline constexpr usize kMsgStepIdOffset = 0x34u;
inline constexpr usize kMsgCueCounterOffset = 0x38u;
inline constexpr usize kMsgCueTimerOffset = 0x3Au;

// Verified LP64 offsets for MenuPanelTask (size 0x28).
inline constexpr usize kPanelStateOffset = 0x03u;
inline constexpr usize kPanelPosXOffset = 0x04u;
inline constexpr usize kPanelPosYOffset = 0x06u;
inline constexpr usize kPanelItemTypeOffset = 0x08u;
inline constexpr usize kPanelItemDimmedOffset = 0x09u;
inline constexpr usize kPanelItemGroupOffset = 0x0Au;
inline constexpr usize kPanelItemFirstOffset = 0x0Bu;
inline constexpr usize kPanelItemCursorOffset = 0x0Cu;
inline constexpr usize kPanelFlagsOffset = 0x0Du;
inline constexpr usize kPanelMsgIdOffset = 0x10u;
inline constexpr usize kPanelMsgWOffset = 0x12u;
inline constexpr usize kPanelListTabsOffset = 0x10u;
inline constexpr usize kPanelListScrollOffset = 0x12u;
inline constexpr usize kPanelItemTableOffset = 0x20u;

inline constexpr u16 kChoiceTimerDisabled = 0xFFFFu;
inline constexpr i16 kChoiceRampStep = 2;
inline constexpr i8 kChoiceBobLimit = 3;
inline constexpr i8 kChoiceBlinkLimit = -10;
inline constexpr u16 kChoiceHoldFrames = 15u;
inline constexpr u16 kChoiceStepFrames = 3u;

inline constexpr u16 kFlagTimerActive = 0x0001u;
inline constexpr u16 kFlagRequestPending = 0x0008u;
inline constexpr u16 kFlagNoInputWait = 0x0010u;
inline constexpr u16 kFlagForceStep = 0x0100u;

inline constexpr u8 kMsgStateRunScript = 0u;
inline constexpr u8 kMsgStateWaitTimer = 1u;
inline constexpr u8 kMsgStateEnd = 2u;
inline constexpr u8 kMsgStatePage = 3u;
inline constexpr u8 kMsgStateChoice = 4u;
inline constexpr u8 kMsgStateScrollChoice = 5u;
inline constexpr u8 kMsgStateBoxEnd = 7u;

inline constexpr u8 kTextStreamAnimated = 0x20u;
inline constexpr u8 kTextDialogueLineHeight = 14u;
inline constexpr u8 kStringPage = 0x02u;
inline constexpr u8 kStringSe = 0x0Au;
inline constexpr u8 kStringGap = 0x0Bu;
inline constexpr u8 kStringBox = 0x0Cu;
inline constexpr u8 kStringOffset = 0x0Du;
inline constexpr u8 kStringCursor = 0x0Eu;
inline constexpr u8 kStringStyle = 0x0Fu;
inline constexpr u8 kStringStyleAlt = 0x10u;
inline constexpr u8 kStringWait = 0x11u;
inline constexpr u8 kStringChoice = 0x14u;
inline constexpr u8 kStringBoxEnd = 0x16u;
inline constexpr u8 kStringBackspace = 0x90u;
inline constexpr u16 kSndBankArea = 2u;

inline constexpr i16 kPanelStepX = 32;
inline constexpr i16 kPanelStepY = 16;
inline constexpr i16 kPanelFloorX = -170;
inline constexpr i16 kPanelHiddenY = -20;
inline constexpr i16 kScreenWidth = 320;
inline constexpr i16 kPanelLeftClamp = 152;
inline constexpr u8 kItemCategoryVital = 4u;
inline constexpr u8 kInvSlotsPerCategory = 128u;
inline constexpr u8 kInvVitalItemSlots = 32u;
inline constexpr u8 kMenuLabelLength = 16u;
inline constexpr u8 kUiSpriteAltPage = 1u;
inline constexpr u8 kUiSpriteFrameTopEdge = 1u;
inline constexpr u8 kUiSpriteFrameLeftEdge = 4u;
inline constexpr u8 kUiSpriteListRightTop = 22u;
inline constexpr u8 kUiSpriteListRightEdge = 23u;
inline constexpr u8 kUiSpriteListBottomRight = 24u;
inline constexpr u8 kUiSpriteListBottomLeft = 25u;
inline constexpr u8 kUiSpriteListBottomEdge = 26u;
inline constexpr u8 kUiSpriteListBottomJoin = 27u;
inline constexpr u8 kUiSpriteListCountEdge = 28u;
inline constexpr u8 kUiSpriteListCountRight = 29u;

using VoidFn = void (*)();

struct ChoiceMotionEntry {
    u8 mode{};
    i8 scroll_delta{};
    u16 timer{};
};

inline void choice_ramp_begin(u8* msg) noexcept {
    write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) | kFlagRequestPending));
    if (read_at<u16>(msg, kMsgChoiceTimerOffset) == 0u) {
        write_at<u16>(msg, kMsgChoiceTimerOffset, 1u);
        msg[kMsgChoiceStepOffset] = static_cast<u8>(msg[kMsgChoiceStepOffset] + 1u);
    }
}

inline void choice_ramp_step(u8* msg, u16* window_channel) noexcept {
    if (read_at<u16>(msg, kMsgChoiceTimerOffset) != 0u) {
        return;
    }
    const i16 cur = read_at<i16>(msg, kMsgCueCounterOffset);
    const i16 delta = (msg[kMsgChoiceModeOffset] == 2u) ? static_cast<i16>(-kChoiceRampStep) : kChoiceRampStep;
    const auto ramp = static_cast<i16>(cur + delta);
    write_at<i16>(msg, kMsgCueCounterOffset, ramp);
    const bool done = (msg[kMsgChoiceModeOffset] == 2u) ? (ramp < 0) : (ramp > 0);
    if (done) {
        write_at<i16>(msg, kMsgCueCounterOffset, 0);
        msg[kMsgChoiceModeOffset] = 0u;
        *window_channel = static_cast<u16>(*window_channel & ~kFlagRequestPending);
    }
    write_at<u16>(msg, kMsgChoiceTimerOffset, 1u);
}

inline void choice_ramp_update(u8* msg, u16* window_channel) noexcept {
    if (msg[kMsgChoiceStepOffset] == 0u) {
        choice_ramp_begin(msg);
    } else {
        choice_ramp_step(msg, window_channel);
    }
    const u16 timer = read_at<u16>(msg, kMsgChoiceTimerOffset);
    if (timer != kChoiceTimerDisabled) {
        write_at<u16>(msg, kMsgChoiceTimerOffset, static_cast<u16>(timer - 1u));
    }
}

inline void choice_bob(u8* msg, i8* bob_offset, u8* blink_offset) noexcept {
    const u8 step = msg[kMsgChoiceStepOffset];
    i8 pos = *bob_offset;
    if (step != 0u) {
        if (pos == kChoiceBobLimit) {
            msg[kMsgChoiceStepOffset] = static_cast<u8>(step - 1u);
            return;
        }
        pos = static_cast<i8>(pos + 1);
    } else {
        if (pos == -kChoiceBobLimit) {
            msg[kMsgChoiceStepOffset] = static_cast<u8>(step + 1u);
            return;
        }
        pos = static_cast<i8>(pos - 1);
    }
    *bob_offset = pos;
    const u16 cue_timer = read_at<u16>(msg, kMsgCueTimerOffset);
    if (cue_timer != 0u) {
        write_at<u16>(msg, kMsgCueTimerOffset, static_cast<u16>(cue_timer - 1u));
        return;
    }
    const u8 next_blink = static_cast<u8>(*blink_offset + static_cast<u8>(read_at<i16>(msg, kMsgCueCounterOffset)));
    *blink_offset = next_blink;
    const auto signed_blink = static_cast<i8>(next_blink);
    if (signed_blink == 0) {
        write_at<u16>(msg, kMsgCueTimerOffset, kChoiceHoldFrames);
        const u16 timer = read_at<u16>(msg, kMsgChoiceTimerOffset);
        write_at<i16>(msg, kMsgCueCounterOffset, -1);
        if (timer != kChoiceTimerDisabled) {
            write_at<u16>(msg, kMsgChoiceTimerOffset, static_cast<u16>(timer - 1u));
            if (timer == 0u) {
                msg[kMsgChoiceModeOffset] = 0u;
                *blink_offset = 0u;
                *bob_offset = 0;
            }
        }
    } else if (signed_blink == kChoiceBlinkLimit) {
        write_at<u16>(msg, kMsgCueTimerOffset, kChoiceHoldFrames);
        write_at<i16>(msg, kMsgCueCounterOffset, 1);
    } else {
        write_at<u16>(msg, kMsgCueTimerOffset, kChoiceStepFrames);
    }
}

inline void choice_shift_begin(u8* msg) noexcept {
    const auto shifted = static_cast<u16>(read_at<u16>(msg, kMsgCueCounterOffset) << 4);
    write_at<u16>(msg, kMsgCueCounterOffset, shifted);
    write_at<u16>(msg, kMsgCueTimerOffset, read_at<u16>(msg, kMsgChoiceTimerOffset));
    msg[kMsgChoiceStepOffset] = static_cast<u8>(msg[kMsgChoiceStepOffset] + 1u);
}

inline void choice_shift_step(u8* msg, u8* blink_offset) noexcept {
    const u16 cue_timer = read_at<u16>(msg, kMsgCueTimerOffset);
    const u8 value = static_cast<u8>(*blink_offset + static_cast<u8>(cue_timer >> 8));
    const auto delta = read_at<i16>(msg, kMsgCueCounterOffset);
    *blink_offset = value;
    write_at<u16>(msg, kMsgCueTimerOffset, static_cast<u16>(cue_timer + delta));
    if (static_cast<i8>(value) >= 0) {
        *blink_offset = 0u;
        msg[kMsgChoiceModeOffset] = 0u;
    }
}

inline void choice_shift_update(u8* msg, u8* blink_offset) noexcept {
    if (msg[kMsgChoiceStepOffset] == 0u) {
        choice_shift_begin(msg);
    } else {
        choice_shift_step(msg, blink_offset);
    }
}

struct MessageScriptContext {
    u8* msg = nullptr;
    const u8* text_vars = nullptr;
    const u8* char_names = nullptr;
    u8 leader_char_id = 0u;
    const u8* char_slot = nullptr;
    const u8* (*resolve_link)(u8 index) = nullptr;
    const u8* anim_state = nullptr; // GameUITextState (msg + kMsgFlagsOffset)
    void (*draw_glyph)(i32 color, const u8* text) = nullptr;
    void (*draw_text)(i32 x, i32 y, i32 color, i32 max_len, const u8* text) = nullptr;
    const ChoiceMotionEntry* choice_motions = nullptr;
    const u8* speed_delays = nullptr;
    u8 message_speed = 0u;
    u16 pad_held = 0u;
    u16 speed_up_mask = 0u;
    void (*play_se)(i32 id) = nullptr;
};

struct DrawScriptCursor {
    const u8* p = nullptr;
    const u8* saved = nullptr;
    u8 flags = 0u;
    u8 count = 0u;
    u8 color = gfx_ui_ops::kTextNormal;
    u8 drawn = 0u;
};

inline bool draw_script_control(const MessageScriptContext& ctx, DrawScriptCursor& st, u8 op) {
    if (op == kStringSe || op == gfx_ui_ops::kStringGoto || op == kStringBox || op == kStringStyle ||
        op == kStringChoice) {
        if (op == gfx_ui_ops::kStringGoto) {
            st.flags |= gfx_ui_ops::kTextStreamInSub;
            st.saved = st.p;
            st.count = gfx_ui_ops::kCharNameLength + 1u;
            st.p =
                ctx.char_names + static_cast<usize>(ctx.char_slot[ctx.leader_char_id]) * gfx_ui_ops::kPartyRecordStride;
        } else {
            ++st.p;
        }
        return true;
    }
    if (op == gfx_ui_ops::kStringEnd && (st.flags & gfx_ui_ops::kTextStreamInSub) != 0u) {
        st.p = st.saved++;
        st.flags = static_cast<u8>(st.flags & ~gfx_ui_ops::kTextStreamInSub);
        return true;
    }
    if (op == gfx_ui_ops::kStringNewline) {
        write_at<u16>(ctx.msg, kMsgTextXOffset, read_at<u16>(ctx.msg, kMsgOriginXOffset));
        write_at<u16>(ctx.msg, kMsgTextYOffset,
                      static_cast<u16>(read_at<u16>(ctx.msg, kMsgTextYOffset) + kTextDialogueLineHeight));
        return true;
    }
    if (op == gfx_ui_ops::kStringVar) {
        st.flags |= gfx_ui_ops::kTextStreamInSub;
        ++st.p;
        st.saved = st.p;
        st.count = gfx_ui_ops::kTextVariableLength + 1u;
        st.p = (ctx.text_vars - 1) + (static_cast<usize>(*st.p) << gfx_ui_ops::kTextVariableShift);
        return true;
    }
    if (op == gfx_ui_ops::kStringInsert) {
        st.flags |= gfx_ui_ops::kTextStreamInSub;
        ++st.p;
        st.saved = st.p;
        st.count = gfx_ui_ops::kCharNameLength + 1u;
        st.p = ctx.char_names + static_cast<usize>(*st.p) * gfx_ui_ops::kPartyRecordStride;
        return true;
    }
    if (op == gfx_ui_ops::kStringColor) {
        st.color = *++st.p;
        return true;
    }
    if (op == gfx_ui_ops::kStringNoColor) {
        st.color = gfx_ui_ops::kTextNormal;
        return true;
    }
    if (op == gfx_ui_ops::kStringLink) {
        st.flags |= gfx_ui_ops::kTextStreamInSub;
        ++st.p;
        st.saved = st.p;
        st.count = gfx_ui_ops::kTextLinkMaxLength + 1u;
        st.p = ctx.resolve_link(*st.p);
        return true;
    }
    return false;
}

inline void draw_script_glyph(const MessageScriptContext& ctx, DrawScriptCursor& st, u8 op) {
    if (op == kStringBackspace && read_at<u16>(ctx.msg, kMsgTextXOffset) == read_at<u16>(ctx.msg, kMsgOriginXOffset)) {
        write_at<u16>(ctx.msg, kMsgTextXOffset,
                      static_cast<u16>(read_at<u16>(ctx.msg, kMsgTextXOffset) - gfx_ui_ops::kTextGlyphWidth));
    }
    const u8 phase = ctx.msg[kMsgPhaseOffset];
    if ((st.flags & kTextStreamAnimated) != 0u) {
        const auto state_flags = read_at<u16>(ctx.msg, kMsgFlagsOffset);
        if ((state_flags & kFlagRequestPending) != 0u) {
            ctx.draw_glyph(st.color, st.p);
        } else {
            const auto gx = static_cast<i32>(read_at<i16>(ctx.msg, kMsgTextXOffset)) +
                            static_cast<i32>(static_cast<i8>(ctx.msg[kMsgPhaseOffset + 2u]));
            const auto gy = static_cast<i32>(read_at<i16>(ctx.msg, kMsgTextYOffset)) +
                            static_cast<i32>(static_cast<i8>(ctx.msg[kMsgPhaseOffset + 3u]));
            ctx.draw_text(gx, gy, (st.color + static_cast<i32>(phase) * 16) & 0xFF, 1, st.p);
        }
    } else {
        ctx.draw_text(read_at<i16>(ctx.msg, kMsgTextXOffset), read_at<i16>(ctx.msg, kMsgTextYOffset),
                      (st.color + static_cast<i32>(phase) * 16) & 0xFF, 1, st.p);
    }
    if (op == gfx_ui_ops::kStringSkip || op == gfx_ui_ops::kStringSkipAlt || op == gfx_ui_ops::kStringNum) {
        ++st.p;
    }
    ++st.drawn;
    write_at<u16>(ctx.msg, kMsgTextXOffset,
                  static_cast<u16>(read_at<u16>(ctx.msg, kMsgTextXOffset) + gfx_ui_ops::kTextGlyphWidth));
}

inline void message_draw_script(const MessageScriptContext& ctx) {
    write_at<u16>(ctx.msg, kMsgTextXOffset, read_at<u16>(ctx.msg, kMsgOriginXOffset));
    write_at<u16>(ctx.msg, kMsgTextYOffset, read_at<u16>(ctx.msg, kMsgOriginYOffset));
    if (ctx.msg[kMsgIndexOffset] == 0u) {
        return;
    }
    DrawScriptCursor st{.p = read_at<const u8*>(ctx.msg, kMsgEntryOffset)};
    do {
        if ((st.flags & gfx_ui_ops::kTextStreamInSub) != 0u && --st.count == 0u) {
            st.p = st.saved + 1;
            st.flags = static_cast<u8>(st.flags & ~gfx_ui_ops::kTextStreamInSub);
        }
        const u8 op = *st.p;
        if (!draw_script_control(ctx, st, op)) {
            if (op == kStringOffset) {
                st.flags |= kTextStreamAnimated;
            } else if (op == kStringCursor) {
                st.flags = static_cast<u8>(st.flags & ~kTextStreamAnimated);
            } else if (op != gfx_ui_ops::kStringEnd && op != kStringPage && op != gfx_ui_ops::kStringNop &&
                       op != kStringGap && op != kStringStyleAlt && op != kStringWait && op != kStringBoxEnd) {
                draw_script_glyph(ctx, st, op);
            }
        }
        ++st.p;
    } while (ctx.msg[kMsgIndexOffset] != st.drawn);
}

inline bool run_script_sub(const MessageScriptContext& ctx, u8 op) {
    u8* const msg = ctx.msg;
    u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    const auto* cursor = read_at<const u8*>(msg, kMsgCursorOffset);
    if (op == gfx_ui_ops::kStringVar) {
        ++cursor;
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags | kFlagTimerActive));
        write_at<const u8*>(msg, kMsgReturnCursorOffset, cursor);
        msg[kMsgReturnCountOffset] = gfx_ui_ops::kTextVariableLength + 1u;
        write_at<const u8*>(msg, kMsgCursorOffset,
                            (ctx.text_vars - 1) + (static_cast<usize>(*cursor) << gfx_ui_ops::kTextVariableShift));
        return false;
    }
    if (op == gfx_ui_ops::kStringGoto) {
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags | kFlagTimerActive));
        write_at<const u8*>(msg, kMsgReturnCursorOffset, cursor);
        msg[kMsgReturnCountOffset] = gfx_ui_ops::kCharNameLength + 1u;
        const auto slot = static_cast<usize>(ctx.char_slot[ctx.leader_char_id]);
        write_at<const u8*>(msg, kMsgCursorOffset, ctx.char_names + slot * gfx_ui_ops::kPartyRecordStride);
        return false;
    }
    if (op == gfx_ui_ops::kStringInsert) {
        ++cursor;
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags | kFlagTimerActive));
        write_at<const u8*>(msg, kMsgReturnCursorOffset, cursor);
        msg[kMsgReturnCountOffset] = gfx_ui_ops::kCharNameLength + 1u;
        write_at<const u8*>(msg, kMsgCursorOffset,
                            ctx.char_names + static_cast<usize>(*cursor) * gfx_ui_ops::kPartyRecordStride);
        return false;
    }
    if (op == gfx_ui_ops::kStringLink) {
        ++cursor;
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags | kFlagTimerActive));
        write_at<const u8*>(msg, kMsgReturnCursorOffset, cursor);
        const u8 idx = *cursor;
        const auto* base = ctx.resolve_link(0u);
        const auto off = read_at<u16>(cursor, static_cast<usize>(idx) * 2u);
        write_at<const u8*>(msg, kMsgCursorOffset, base + off);
        msg[kMsgReturnCountOffset] = gfx_ui_ops::kTextLinkMaxLength + 1u;
        return true;
    }
    return true;
}

inline bool run_script_branch(const MessageScriptContext& ctx, u8 op) {
    u8* const msg = ctx.msg;
    u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    const auto* cursor = read_at<const u8*>(msg, kMsgCursorOffset);
    if (op == gfx_ui_ops::kStringEnd) {
        if ((flags & kFlagTimerActive) != 0u) {
            write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags & ~kFlagTimerActive));
            write_at<const u8*>(msg, kMsgCursorOffset, read_at<const u8*>(msg, kMsgReturnCursorOffset));
            return true;
        }
        msg[kMsgStateOffset] = kMsgStateEnd;
        return false;
    }
    if (op == kStringBoxEnd) {
        write_at<const u8*>(msg, kMsgCursorOffset, cursor + 1);
        msg[kMsgCountOffset] = cursor[1];
        msg[kMsgStateOffset] = kMsgStateBoxEnd;
        return false;
    }
    if (op == kStringGap) {
        msg[kMsgStateOffset] = kMsgStateWaitTimer;
        msg[kMsgCountOffset] = static_cast<u8>(msg[kMsgCountOffset] + 8u);
        return false;
    }
    if (op == kStringPage) {
        msg[kMsgStateOffset] = kMsgStatePage;
        return false;
    }
    if (op == kStringChoice) {
        const u8 count = cursor[1];
        const u8 pack = cursor[3];
        write_at<const u8*>(msg, kMsgCursorOffset, cursor + 3);
        msg[kMsgStepIdOffset] = count;
        msg[kMsgStepIdOffset + 1u] = static_cast<u8>(pack >> 4);
        msg[kMsgStepIdOffset + 2u] = static_cast<u8>((pack & 0x0Fu) - 1u);
        msg[kMsgStateOffset] = ((pack >> 4) == 0u) ? kMsgStateScrollChoice : kMsgStateChoice;
        return false;
    }
    return true;
}

inline bool run_script_step_char(const MessageScriptContext& ctx, u8 op) {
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
        msg[kMsgStateOffset] = (delay == 0u) ? kMsgStateRunScript : kMsgStateWaitTimer;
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

inline bool is_script_sub_op(u8 op) noexcept {
    return op == gfx_ui_ops::kStringVar || op == gfx_ui_ops::kStringGoto || op == gfx_ui_ops::kStringInsert ||
           op == gfx_ui_ops::kStringLink;
}

inline bool is_script_branch_op(u8 op) noexcept {
    return op == gfx_ui_ops::kStringEnd || op == kStringBoxEnd || op == kStringGap || op == kStringPage ||
           op == kStringChoice;
}

inline bool is_script_noop_op(u8 op) noexcept {
    return op == gfx_ui_ops::kStringNewline || op == gfx_ui_ops::kStringNoColor || op == gfx_ui_ops::kStringNop ||
           op == kStringOffset || op == kStringCursor;
}

inline bool dispatch_script_op(const MessageScriptContext& ctx, u8 op) {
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
    return is_script_noop_op(op) ? true : run_script_step_char(ctx, op);
}

inline void message_run_script(const MessageScriptContext& ctx) {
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

inline void panel_advance(u8* panel, usize field_offset, i16 step, i16 limit) noexcept {
    const auto next = static_cast<i16>(read_at<i16>(panel, field_offset) + step);
    write_at<i16>(panel, field_offset, next);
    if (next >= limit + 1) {
        write_at<i16>(panel, field_offset, limit);
        panel[kPanelStateOffset] = 0u;
    }
}

inline void panel_retreat(u8* panel, usize field_offset, i16 step, i16 limit) noexcept {
    const auto next = static_cast<i16>(read_at<i16>(panel, field_offset) - step);
    write_at<i16>(panel, field_offset, next);
    if (next < limit) {
        write_at<i16>(panel, field_offset, limit);
        panel[kPanelStateOffset] = 0u;
    }
}

inline void panel_slide_left(u8* panel) noexcept {
    const auto val = static_cast<i16>(read_at<i16>(panel, kPanelPosXOffset) - kPanelStepX);
    write_at<i16>(panel, kPanelPosXOffset, val);
    if (val < kPanelLeftClamp) {
        write_at<i16>(panel, kPanelPosXOffset, kPanelLeftClamp);
        panel[kPanelStateOffset] = 0u;
    }
}

inline void ui_window_draw_slice(const PrimOps& ops, u8* prim, i16 x, i16 y, i16 w, i16 h, u8 u, u8 v, u8 uw, u8 vh) {
    set_xy(prim, 0x0Cu, x, y);
    set_xy(prim, 0x14u, static_cast<i16>(x + w), y);
    set_xy(prim, 0x1Cu, x, static_cast<i16>(y + h));
    set_xy(prim, 0x24u, static_cast<i16>(x + w), static_cast<i16>(y + h));
    prim[0x10u] = u;
    prim[0x11u] = v;
    prim[0x18u] = static_cast<u8>(u + uw);
    prim[0x19u] = v;
    prim[0x20u] = u;
    prim[0x21u] = static_cast<u8>(v + vh);
    prim[0x28u] = static_cast<u8>(u + uw);
    prim[0x29u] = static_cast<u8>(v + vh);
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizePolyFt4);
}

inline void ui_window_draw(const PrimOps& ops, u16 x, u16 y, u16 width, u16 height, i32 frame_flags, u8 palette) {
    const auto flags = static_cast<u8>(frame_flags);
    const i32 style = frame_flags & 0x0F;
    const u8 color = (style == 1) ? 0x48u : 0xACu;
    const auto font_tpage = static_cast<i32>(make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf,
                                                        gfx_ui_ops::kFontTpageX, gfx_ui_ops::kFontTpageY));

    gfx_ui_ops::emit_draw_mode_with_rect(ops, 0, gfx_ui_ops::kUiTexwinY, 16, 16, font_tpage);
    u8* prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    const auto clut_x =
        static_cast<u16>((style == 2) ? ((static_cast<u32>(palette) << 5) | 0x10u) : (static_cast<u32>(palette) << 5));
    const auto clut_y = static_cast<u16>(gfx_ui_ops::kStagePaletteY + 1u);
    if (style == 2) {
        set_semi_trans(prim, true);
    }
    set_rgb(prim, gfx_ui_ops::kPrimRgbOffset, color, color, color);
    write_at<u16>(prim, 0x12u, make_clut(clut_x, clut_y));
    write_at<u16>(prim, 0x1Au, static_cast<u16>(font_tpage));
    ui_window_draw_slice(ops, prim, static_cast<i16>(x), static_cast<i16>(y), 4, static_cast<i16>(height),
                         static_cast<u8>(x), static_cast<u8>(y), 4u, static_cast<u8>(height));
    if ((flags & 0x80u) != 0u) {
        write_at<i16>(prim, 0x0Eu, static_cast<i16>(read_at<i16>(prim, 0x0Eu) + 4));
        prim[0x11u] = static_cast<u8>(prim[0x11u] + 4u);
    }
    if ((flags & 0x20u) != 0u) {
        write_at<i16>(prim, 0x1Eu, static_cast<i16>(read_at<i16>(prim, 0x1Eu) - 4));
        prim[0x21u] = static_cast<u8>(prim[0x21u] - 4u);
    }
    const auto* src = prim;
    if (width < 256u) {
        prim = *ops.cursor;
        std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
        ui_window_draw_slice(ops, prim, static_cast<i16>(x + 4u), static_cast<i16>(y), static_cast<i16>(width - 8u),
                             static_cast<i16>(height), 0u, 0u, static_cast<u8>(width - 8u), static_cast<u8>(height));
    } else {
        const auto half = static_cast<u16>(width >> 1);
        prim = *ops.cursor;
        std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
        ui_window_draw_slice(ops, prim, static_cast<i16>(x + 4u), static_cast<i16>(y), static_cast<i16>(half - 4u),
                             static_cast<i16>(height), 0u, 0u, static_cast<u8>(half - 4u), static_cast<u8>(height));
        prim = *ops.cursor;
        std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
        ui_window_draw_slice(ops, prim, static_cast<i16>(x + half), static_cast<i16>(y), static_cast<i16>(half - 4u),
                             static_cast<i16>(height), 0u, 0u, static_cast<u8>(half - 4u), static_cast<u8>(height));
    }
    prim = *ops.cursor;
    std::memcpy(prim, src, gfx_ui_ops::kPrimSizePolyFt4);
    ui_window_draw_slice(ops, prim, static_cast<i16>(x + width - 4u), static_cast<i16>(y), 4, static_cast<i16>(height),
                         static_cast<u8>(x + width - 4u), static_cast<u8>(y), 4u, static_cast<u8>(height));
    if ((flags & 0x40u) != 0u) {
        write_at<i16>(prim, 0x16u, static_cast<i16>(read_at<i16>(prim, 0x16u) + 4));
        prim[0x19u] = static_cast<u8>(prim[0x19u] + 4u);
    }
    if ((flags & 0x10u) != 0u) {
        write_at<i16>(prim, 0x26u, static_cast<i16>(read_at<i16>(prim, 0x26u) - 4));
        prim[0x29u] = static_cast<u8>(prim[0x29u] - 4u);
    }
    gfx_ui_ops::emit_draw_mode_with_rect(ops, 0, 0, 256, 256, font_tpage);
}

inline void ui_glyph_draw(const PrimOps& ops, void (*set_sprt8)(void*), i32 sprite_x, i32 sprite_y, i32 tex_index,
                          i32 dimmed) {
    ops.add_draw_mode(static_cast<i32>(make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf,
                                                  gfx_ui_ops::kFontTpageX, gfx_ui_ops::kFontTpageY)));
    u8* const sprite = *ops.cursor;
    set_sprt8(sprite);
    const u8 shade = ((dimmed & 0xFF) == 0) ? 127u : 40u;
    set_rgb(sprite, gfx_ui_ops::kPrimRgbOffset, shade, shade, shade);
    set_xy(sprite, 0x0Cu, static_cast<i16>(sprite_x + 1), static_cast<i16>(sprite_y));
    sprite[0x10u] = static_cast<u8>((tex_index & 0xFF) * 8 - 56);
    sprite[0x11u] = 248u;
    write_at<u16>(sprite, 0x12u, make_clut(192u, gfx_ui_ops::kStagePaletteY));
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizeSprt8);
}

inline void ui_icon_draw(const PrimOps& ops, void (*set_sprt8)(void*), i32 sprite_x, i32 sprite_y, i32 icon_id,
                         i32 dimmed) {
    ops.add_draw_mode(static_cast<i32>(make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf,
                                                  gfx_ui_ops::kFontTpageX, gfx_ui_ops::kFontTpageY)));
    u8* const sprite = *ops.cursor;
    set_sprt8(sprite);
    const u8 shade = ((dimmed & 0xFF) == 0) ? 128u : 64u;
    set_rgb(sprite, gfx_ui_ops::kPrimRgbOffset, shade, shade, shade);
    set_xy(sprite, 0x0Cu, static_cast<i16>(sprite_x), static_cast<i16>(sprite_y));
    const u8 id = static_cast<u8>(icon_id);
    sprite[0x10u] = static_cast<u8>(id * 8u + 56u);
    sprite[0x11u] = 248u;
    const u16 clut_x = (id == 1u || id == 3u || id == 0x0Fu) ? 224u : 192u;
    write_at<u16>(sprite, 0x12u, make_clut(clut_x, 480u));
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizeSprt8);
}

inline void ui_window_draw_frame(const PrimOps& ops, u16 color, i16 fx, i16 fy, i16 fw, i16 fh, i32 mode_pair_flag) {
    const i32 mode_a = (mode_pair_flag & 1) ? 2 : 1;
    const i32 mode_b = (mode_pair_flag & 1) ? 1 : 2;
    const auto r = static_cast<u8>((color & 0x1Fu) << 3);
    const auto g = static_cast<u8>(((color >> 5) & 0x1Fu) << 3);
    const auto b = static_cast<u8>(((color >> 10) & 0x1Fu) << 3);
    const auto bottom = static_cast<i16>(fy + fh);
    const auto right = static_cast<i16>(fx + fw);
    gfx_ui_ops::draw_line(ops, fx, fy, fx, static_cast<i16>(bottom - 1), r, g, b, mode_a);
    gfx_ui_ops::draw_line(ops, fx, bottom, static_cast<i16>(right - 1), bottom, r, g, b, mode_b);
    gfx_ui_ops::draw_line(ops, right, bottom, right, static_cast<i16>(fy + 1), r, g, b, mode_b);
    gfx_ui_ops::draw_line(ops, right, fy, static_cast<i16>(fx + 1), fy, r, g, b, mode_a);
}

inline void ui_window_draw_outline(const PrimOps& ops, u16 color, i32 x, i32 y, i32 width, i32 height, i32 flags) {
    const i32 mode_a = (flags & 1) ? 2 : 1;
    const i32 mode_b = (flags & 1) ? 1 : 2;
    const auto r = static_cast<u8>((color & 0x1Fu) << 3);
    const auto g = static_cast<u8>(((color >> 5) & 0x1Fu) << 3);
    const auto b = static_cast<u8>(((color >> 10) & 0x1Fu) << 3);
    std::array<i16, 4> c{};
    const auto bits = static_cast<u8>(flags >> 4);
    for (usize i = 0; i < 4u; ++i) {
        c[i] = ((bits & (1u << i)) != 0u) ? 3 : 0;
    }
    const auto left = static_cast<i16>(x);
    const auto top = static_cast<i16>(y);
    const auto right = static_cast<i16>(x + width);
    const auto bottom = static_cast<i16>(y + height);
    gfx_ui_ops::draw_line(ops, left, static_cast<i16>(top + c[0]), left, static_cast<i16>(bottom - c[2] - 1), r, g, b,
                          mode_a);
    if (c[0] != 0) {
        gfx_ui_ops::draw_line(ops, left, static_cast<i16>(bottom - c[2] - 1), static_cast<i16>(left + c[2]), bottom, r,
                              g, b, mode_b);
    }
    gfx_ui_ops::draw_line(ops, static_cast<i16>(left + c[2]), bottom, static_cast<i16>(right - c[3] - 1), bottom, r, g,
                          b, mode_b);
    if (c[1] != 0) {
        gfx_ui_ops::draw_line(ops, static_cast<i16>(right - c[3] - 1), bottom, right, static_cast<i16>(bottom - c[3]),
                              r, g, b, mode_b);
    }
    gfx_ui_ops::draw_line(ops, right, static_cast<i16>(bottom - c[3]), right, static_cast<i16>(top + c[1] + 1), r, g, b,
                          mode_b);
    if (c[2] != 0) {
        gfx_ui_ops::draw_line(ops, right, static_cast<i16>(top + c[1] + 1), static_cast<i16>(right - c[1]), top, r, g,
                              b, mode_a);
    }
    gfx_ui_ops::draw_line(ops, static_cast<i16>(right - c[1]), top, static_cast<i16>(left + c[0] + 1), top, r, g, b,
                          mode_a);
    if (c[3] != 0) {
        gfx_ui_ops::draw_line(ops, static_cast<i16>(left + c[0] + 1), top, left, static_cast<i16>(top + c[0]), r, g, b,
                              mode_a);
    }
}

inline void list_draw_scrollbar(const PrimOps& ops, const u8* marks, u8 thumb_top, i16 x, i16 y, u8 thumb_size,
                                u8 total, u8 track_size) {
    for (u16 i = 0; i < total; ++i) {
        if (marks[i] == 0u) {
            continue;
        }
        u8* const tile = *ops.cursor;
        ops.set_tile(tile);
        const auto m0 = static_cast<u16>((static_cast<u32>(track_size) * i) / total + 3u);
        const auto m1 = static_cast<u16>((static_cast<u32>(track_size) * (i + 1u)) / total + 3u);
        set_xy(tile, 0x0Cu, static_cast<i16>(x + 4), static_cast<i16>(y + m0));
        write_at<i16>(tile, 0x10u, 3);
        write_at<i16>(tile, 0x12u, static_cast<i16>(m1 - m0));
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
    set_xy(poly, 0x0Cu, x, static_cast<i16>(y + top));
    set_xy(poly, 0x14u, static_cast<i16>(x + 8), static_cast<i16>(y + top));
    set_xy(poly, 0x1Cu, x, bottom);
    set_xy(poly, 0x24u, static_cast<i16>(x + 8), bottom);
    poly[0x10u] = 0x58u;
    poly[0x11u] = 0x98u;
    poly[0x18u] = 0x60u;
    poly[0x19u] = 0x98u;
    poly[0x20u] = 0x58u;
    poly[0x21u] = 0x9Fu;
    poly[0x28u] = 0x60u;
    poly[0x29u] = 0x9Fu;
    write_at<u16>(poly, 0x1Au, make_tpage(gfx_ui_ops::kTpageDepth4Bit, gfx_ui_ops::kTpageAbrHalf, 832u, 256u));
    write_at<u16>(poly, 0x12u, make_clut(176u, static_cast<u16>(gfx_ui_ops::kStagePaletteY + 1u)));
    set_rgb(poly, gfx_ui_ops::kPrimRgbOffset, 128u, 128u, 128u);
    add_prim(ops, gfx_ui_ops::kGfxLayerUi, gfx_ui_ops::kPrimSizePolyFt4);
}

struct ItemListContext {
    u8* task = nullptr;
    u8 window_style = 0u;
    u8 party_char_id = 0u;
    u8* const* category_ids = nullptr;
    const u8* const* category_counts = nullptr;
    u8* const* category_labels = nullptr;
    const char* capacity_fmt = nullptr;
    u8* fmt_buffer = nullptr;
    const void* line1_run = nullptr;
    const void* line1_flag_run = nullptr;
    const void* line2_run = nullptr;
    const void* line2_flag_run = nullptr;
    void (*draw_window)(u16 x, u16 y, u16 w, u16 h, i32 flags, u8 palette) = nullptr;
    u8 (*scroll_list)(u8* first, u8* row, u8* count, u8* scroll) = nullptr;
    i32 (*item_passes_test)(u8 type, u8 char_id, u8 group, u8 item_id) = nullptr;
    void (*draw_item_row)(i16 x, i32 y, u8 shade, u8 group, i32 id, i32 qty, i32 flag) = nullptr;
    i32 (*read_cmd_len)(const u8* text) = nullptr;
    void (*draw_text)(i32 x, i32 y, i32 color, i32 max_len, const u8* text) = nullptr;
    void (*format_cap)(u8* dst, const char* fmt, i32 held, i32 cap) = nullptr;
    i32 (*count_held)(u8 group) = nullptr;
    void (*draw_glyph_str)(i32 x, i32 y, i32 color, const u8* text) = nullptr;
    void (*draw_sprite_run)(i16 x, i16 y, const void* run, u8 page) = nullptr;
    void (*draw_sprite)(i16 x, i16 y, u8 id, u8 page) = nullptr;
    void (*draw_scrollbar)(const u8* marks, u8 first, i16 x, i16 y, u8 vis, u8 total, u8 track) = nullptr;
};

inline void draw_item_list_frame(const ItemListContext& ctx, i16 px, i16 py) {
    for (i16 i = 0; i < 10; ++i) {
        ctx.draw_sprite(static_cast<i16>(px + (i + 5) * 8), py, kUiSpriteFrameTopEdge, kUiSpriteAltPage);
    }
    for (i16 i = 0; i < 15; ++i) {
        ctx.draw_sprite(px, static_cast<i16>(py + (i + 3) * 8), kUiSpriteFrameLeftEdge, kUiSpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 144), static_cast<i16>(py + 24), kUiSpriteListRightTop, kUiSpriteAltPage);
    for (i16 i = 0; i < 12; ++i) {
        ctx.draw_sprite(static_cast<i16>(px + 144), static_cast<i16>(py + (i + 5) * 8), kUiSpriteListRightEdge,
                        kUiSpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 144), static_cast<i16>(py + 136), kUiSpriteListBottomRight, kUiSpriteAltPage);
    ctx.draw_sprite(px, static_cast<i16>(py + 144), kUiSpriteListBottomLeft, kUiSpriteAltPage);
    for (i16 i = 0; i < 9; ++i) {
        ctx.draw_sprite(static_cast<i16>(px + (i + 1) * 8), static_cast<i16>(py + 144), kUiSpriteListBottomEdge,
                        kUiSpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 80), static_cast<i16>(py + 144), kUiSpriteListBottomJoin, kUiSpriteAltPage);
    for (i16 i = 0; i < 6; ++i) {
        ctx.draw_sprite(static_cast<i16>(px + (i + 11) * 8), static_cast<i16>(py + 144), kUiSpriteListCountEdge,
                        kUiSpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 136), static_cast<i16>(py + 144), kUiSpriteListCountRight, kUiSpriteAltPage);
}

inline void draw_item_list_panel(const ItemListContext& ctx) {
    u8* const task = ctx.task;
    const auto px = read_at<i16>(task, kPanelPosXOffset);
    const auto py = read_at<i16>(task, kPanelPosYOffset);
    const u8 group = task[kPanelItemGroupOffset];
    const u8 dimmed = task[kPanelItemDimmedOffset];
    ctx.draw_window(static_cast<u16>(px + 3), static_cast<u16>(py + 3), 153u, 154u, dimmed, ctx.window_style);

    u8 row = 0u;
    u8 count = 0u;
    const u8 start = ctx.scroll_list(task + kPanelItemFirstOffset, &row, &count, task + kPanelListScrollOffset);
    auto y = static_cast<i16>(py + static_cast<i8>(row));
    const u8* src = ctx.category_ids[group] + start;
    const u8* qty = ctx.category_counts[group] + start;
    for (i32 i = 0; i < count + 9; ++i, ++src, ++qty, y = static_cast<i16>(y + 13)) {
        if (*src == 0u) {
            continue;
        }
        const i32 blocked =
            (dimmed != 0u ||
             (ctx.item_passes_test(task[kPanelItemTypeOffset], ctx.party_char_id, group, *src) & 0xFF) == 0)
                ? 1
                : 0;
        const i32 slot = static_cast<i32>(task[kPanelItemFirstOffset]) + i;
        const auto shade = static_cast<u8>(std::cmp_equal(slot, task[kPanelFlagsOffset]) ? 2 : ((-blocked) & 7));
        const i32 amount = (group != kItemCategoryVital) ? *qty : 1;
        if (std::cmp_equal(slot, task[kPanelFlagsOffset]) || std::cmp_equal(slot, task[kPanelItemCursorOffset])) {
            if (shade != 7u) {
                ctx.draw_item_row(static_cast<i16>(px + 7), y + 26, 7u, group, *src, amount, 1);
            }
            ctx.draw_item_row(static_cast<i16>(px + 7), y + 24, shade, group, *src, amount, blocked);
        } else {
            ctx.draw_item_row(static_cast<i16>(px + 7), y + 26, shade, group, *src, amount, blocked);
        }
    }
    ctx.draw_window(static_cast<u16>(px + 3), static_cast<u16>(py + 3), 153u, 20u, dimmed, ctx.window_style);
    ctx.draw_window(static_cast<u16>(px + 3), static_cast<u16>(py + 146), 153u, 8u, dimmed, ctx.window_style);
    const u8* label = ctx.category_labels[group];
    const i32 offset = (ctx.read_cmd_len(label) & 0xFF) * 4 - 0x4E;
    const i32 text_color = (dimmed != 0u) ? 7 : 0;
    ctx.draw_text(px - offset, py + 7, text_color, kMenuLabelLength, label);
    const u8 cap = (group != kItemCategoryVital) ? kInvSlotsPerCategory : kInvVitalItemSlots;
    ctx.format_cap(ctx.fmt_buffer, ctx.capacity_fmt, ctx.count_held(group) & 0xFF, cap);
    ctx.draw_glyph_str(px + 85, py + 146, text_color, ctx.fmt_buffer);
    const u16 tabs = read_at<u16>(task, kPanelListTabsOffset);
    ctx.draw_sprite_run(px, py, ((tabs & 2u) != 0u) ? ctx.line1_flag_run : ctx.line1_run, kUiSpriteAltPage);
    ctx.draw_sprite_run(px, py, ((tabs & 1u) != 0u) ? ctx.line2_flag_run : ctx.line2_run, kUiSpriteAltPage);
    write_at<u16>(task, kPanelListTabsOffset, ((tabs & 0xF0u) == 0u) ? 0u : static_cast<u16>(tabs - 0x10u));
    draw_item_list_frame(ctx, px, py);
    ctx.draw_scrollbar(ctx.category_ids[group], task[kPanelItemFirstOffset], static_cast<i16>(px + 144),
                       static_cast<i16>(py + 24), 9u, cap, 0x74u);
}

} // namespace bof3::ui_panel_msg_ops
