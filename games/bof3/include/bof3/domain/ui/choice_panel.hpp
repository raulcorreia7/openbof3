#pragma once

#include <bof3/domain/ui/memory_layout.hpp>

namespace bof3::domain::ui {

inline constexpr usize kWindowTextRowStride = 0x06u;
inline constexpr usize kWindowTextRowColOffset = 0x00u;
inline constexpr usize kWindowTextRowRowOffset = 0x02u;
inline constexpr usize kWindowTextRowScaleOffset = 0x04u;

inline constexpr usize kPanelRowWindowStride = 0x06u;
inline constexpr usize kPanelRowWindowRowOffset = 0x00u;
inline constexpr usize kPanelRowWindowScaleOffset = 0x02u;

inline constexpr u8 kChoiceBoxWidth = 220u;
inline constexpr u16 kChoiceBoxLeft = 48u;
inline constexpr i32 kChoiceTextLeft = 58;

inline void advance_choice_cursor(u8* msg_state, i32 action) noexcept {
    i8 cursor = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    const i8 last_row = read_at<i8>(msg_state, kMsgWinLastRowOffset);
    if ((action & static_cast<i32>(kPadUp)) != 0) {
        cursor = static_cast<i8>(cursor - 1);
        if (cursor < 0) {
            cursor = last_row;
        }
        write_at<i8>(msg_state, kMsgWinSelectionOffset, cursor);
    }
    if ((action & static_cast<i32>(kPadDown)) != 0) {
        cursor = static_cast<i8>(cursor + 1);
        if (last_row < cursor) {
            cursor = 0;
        }
        write_at<i8>(msg_state, kMsgWinSelectionOffset, cursor);
    }
}

inline void scroll_message_choice(u8* msg_state, u16 pad_pressed, u16 confirm_mask,
                                  RepeatedButtonsFn repeated_buttons) {
    if ((pad_pressed & confirm_mask) != 0u) {
        write_at<u8>(msg_state, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg_state, kMsgStepOffset) + 1u));
    }
    const i32 action = repeated_buttons(static_cast<u16>(pad_pressed & (kPadUp | kPadDown)));
    advance_choice_cursor(msg_state, action);
}

inline void update_choice_input(u8* msg_state, u8* panel_tasks, u16 pad_pressed, u16 cancel_mask, u16 confirm_mask,
                                RepeatedButtonsFn repeated_buttons) {
    if ((pad_pressed & cancel_mask) != 0u) {
        write_at<u8>(panel_tasks + kPanelTaskStride, kPanelStateOffset, static_cast<u8>(PanelState::Closing));
        write_at<u8>(panel_tasks, kPanelStateOffset, static_cast<u8>(PanelState::Opening));
        write_at<u8>(msg_state, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg_state, kMsgStepOffset) + 1u));
        return;
    }
    if ((pad_pressed & confirm_mask) != 0u) {
        write_at<u8>(msg_state, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg_state, kMsgStepOffset) + 2u));
        return;
    }
    advance_choice_cursor(msg_state, repeated_buttons(pad_pressed));
}

[[nodiscard]] inline bool is_two_byte_string_control(u8 ch) noexcept {
    return ch == 4u || ch == 5u || ch == 7u || ch == 8u || ch == 9u || ch == 18u || ch == 19u;
}

inline u8 count_choice_lines(const u8* cursor, i8 last_row, u8* row_offsets) noexcept {
    u8 count = 0u;
    for (i32 row = 0; row <= last_row; ++row) {
        row_offsets[static_cast<usize>(row)] = count;
        bool active = true;
        while (active) {
            const u8 ch = *cursor;
            if (ch == 0u) {
                active = false;
                ++count;
            } else if (ch == 1u) {
                ++count;
            } else if (is_two_byte_string_control(ch)) {
                ++cursor;
            }
            ++cursor;
        }
    }
    return count;
}

inline void layout_choice_panel(u8* msg_state, u8* panel) noexcept {
    const u8* cursor = read_at<const u8*>(msg_state, kMsgCursorOffset);
    const i8 last_row = read_at<i8>(msg_state, kMsgWinLastRowOffset);
    const u8 count = count_choice_lines(cursor, last_row, msg_state + kMsgChoiceRowYOffset);
    const i32 height = static_cast<i32>(count) * kTextChoiceLineHeight;
    const auto box_h = static_cast<u8>(height + 8 + last_row * 2);
    write_at<u8>(panel, kPanelBoxWOffset, kChoiceBoxWidth);
    write_at<u8>(panel, kPanelBoxHOffset, box_h);
    write_at<i16>(panel, kPanelPosXOffset, static_cast<i16>(((kChoiceBoxWidth >> 1) + kChoiceBoxLeft) * 16));
    const auto center_y = static_cast<i16>((static_cast<i32>(box_h) >> 1) + kScreenHalfHeight);
    write_at<i16>(panel, kPanelPosYOffset, static_cast<i16>((center_y - (height >> 1)) << 4));
    write_at<u16>(panel, kPanelCellsOffset + 0u, 0u);
    write_at<u16>(panel, kPanelCellsOffset + 2u, 0u);
    write_at<u16>(panel, kPanelCellsOffset + 4u, static_cast<u16>((kChoiceBoxWidth * 16) / 5));
    write_at<u16>(panel, kPanelCellsOffset + 6u, static_cast<u16>((box_h * 16) / 5));
    write_at<u16>(panel, kPanelCellsOffset + 8u, kChoiceBoxLeft);
    write_at<i16>(panel, kPanelCellsOffset + 10u, static_cast<i16>(kScreenHalfHeight - (height + last_row) / 2));
    const auto base_y = static_cast<u8>((kScreenHalfHeight + 4) - (height + last_row) / 2);
    for (i32 i = 0; i <= last_row; ++i) {
        const usize slot = kMsgChoiceRowYOffset + static_cast<usize>(i);
        msg_state[slot] = static_cast<u8>(base_y + msg_state[slot] * kTextChoiceLineHeight + i * 2);
    }
}

inline void draw_preset_choice_rows(const u8* msg_state, const u8* panel, const u8* layouts, TextDrawAtFn draw_text) {
    const i8 last_row = read_at<i8>(msg_state, kMsgWinLastRowOffset);
    if (last_row < 0) {
        return;
    }
    const u8 panel_idx = read_at<u8>(msg_state, kMsgWinPanelIndexOffset);
    const u8* layout = layouts + static_cast<usize>(panel_idx) * kWindowTextRowStride;
    const i16 col_off = read_at<i16>(layout, kWindowTextRowColOffset);
    const u16 row_off = read_at<u16>(layout, kWindowTextRowRowOffset);
    const i16 scale = read_at<i16>(layout, kWindowTextRowScaleOffset);
    u8* cursor = read_at<u8*>(msg_state, kMsgCursorOffset);
    for (i32 i = 0; i <= last_row; ++i) {
        const i32 x = (col_off + (read_at<i16>(panel, kPanelPosXOffset) >> 4)) & 0xFFFF;
        const i32 y = (row_off + (read_at<i16>(panel, kPanelPosYOffset) >> 4) + scale * i) & 0xFFFF;
        cursor = draw_text(x, y, cursor);
    }
}

inline void draw_choice_text_rows(const u8* msg_state, TextDrawAtFn draw_text) {
    const i8 last_row = read_at<i8>(msg_state, kMsgWinLastRowOffset);
    u8* cursor = read_at<u8*>(msg_state, kMsgCursorOffset);
    for (i32 i = 0; i <= last_row; ++i) {
        cursor = draw_text(kChoiceTextLeft, msg_state[kMsgChoiceRowYOffset + static_cast<usize>(i)], cursor);
    }
}

inline void draw_preset_choice_cursor(const u8* msg_state, const u8* panel, const u8* row_offsets,
                                      CursorDrawFn draw_cursor) {
    const u8 index = read_at<u8>(msg_state, kMsgWinPanelIndexOffset);
    const u8* entry = row_offsets + static_cast<usize>(index) * kPanelRowWindowStride;
    const i32 row_delta =
        read_at<i16>(entry, kPanelRowWindowScaleOffset) * read_at<i8>(msg_state, kMsgWinSelectionOffset);
    const auto x = static_cast<u16>((read_at<i16>(panel, kPanelPosXOffset) >> 4) + 4);
    const auto y = static_cast<u16>((read_at<i16>(panel, kPanelPosYOffset) >> 4) +
                                    read_at<i16>(entry, kPanelRowWindowRowOffset) + row_delta);
    draw_cursor(x, y, 0);
}

inline void draw_choice_cursor(const u8* msg_state, const u8* panel, CursorDrawFn draw_cursor) {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    const auto x = static_cast<u16>((read_at<i16>(panel, kPanelPosXOffset) >> 4) + 4);
    const u16 y = msg_state[kMsgChoiceRowYOffset + static_cast<usize>(sel)];
    draw_cursor(x, y, 0);
}

inline void set_choice_answer(u8* msg_state, const u16* answer_messages, u8 row) noexcept {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    write_at<u16>(msg_state, kMsgRequestOffset, answer_messages[row + sel]);
}

inline void set_yes_no_answer(u8* msg_state, const u16* answer_messages, i8* yes_no_cursor) noexcept {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    write_at<u16>(msg_state, kMsgRequestOffset, answer_messages[sel]);
    if (sel == 0) {
        *yes_no_cursor = 1;
    } else if (sel == 1) {
        *yes_no_cursor = 0;
    }
}

inline void set_delayed_answer(u8* msg_state, const u16* answer_messages, u8* script_vars, u8 row, u8 delay0,
                               u8 delay1) noexcept {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    write_at<u16>(msg_state, kMsgRequestOffset, answer_messages[row + sel]);
    if (sel == 0) {
        script_vars[0] = delay0;
    } else if (sel == 1) {
        script_vars[0] = delay1;
    }
}

} // namespace bof3::domain::ui
