#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::ui_palette_ops {

// Verified LP64 offsets for MessageState, MessageWindow, MenuPanelTask, PadState, and Palette structures.
inline constexpr usize kMsgStateOffset = 0x00u;
inline constexpr usize kMsgStepOffset = 0x01u;
inline constexpr usize kMsgFlagsOffset = 0x04u;
inline constexpr usize kMsgCountOffset = 0x06u;
inline constexpr usize kMsgRequestOffset = 0x08u;
inline constexpr usize kMsgEntryOffset = 0x10u;
inline constexpr usize kMsgCursorOffset = 0x18u;
inline constexpr usize kMsgPhaseOffset = 0x28u;
inline constexpr usize kMsgIndexOffset = 0x29u;
inline constexpr usize kMsgWindowOffset = 0x2Cu;
inline constexpr usize kMsgWinTextXOffset = kMsgWindowOffset + 0x00u;
inline constexpr usize kMsgWinTextYOffset = kMsgWindowOffset + 0x02u;
inline constexpr usize kMsgWinOriginXOffset = kMsgWindowOffset + 0x04u;
inline constexpr usize kMsgWinPanelIndexOffset = kMsgWindowOffset + 0x09u;
inline constexpr usize kMsgWinLastRowOffset = kMsgWindowOffset + 0x0Au;
inline constexpr usize kMsgWinSelectionOffset = kMsgWindowOffset + 0x0Bu;
inline constexpr usize kMsgWinCueCounterOffset = kMsgWindowOffset + 0x0Cu;
inline constexpr usize kMsgChoiceRowYOffset = 0x3Fu;

inline constexpr usize kMenuPanelStride = 0x28u;
inline constexpr usize kMenuPanelStateOffset = 0x03u;
inline constexpr usize kMenuPanelPosXOffset = 0x04u;
inline constexpr usize kMenuPanelPosYOffset = 0x06u;
inline constexpr usize kMenuPanelBoxWOffset = 0x0Au;
inline constexpr usize kMenuPanelBoxHOffset = 0x0Bu;
inline constexpr usize kMenuPanelCellsOffset = 0x10u;
inline constexpr usize kBattleOwnerOffset = 0x0Au;

inline constexpr usize kPadPressedOffset = 0x04u;

inline constexpr usize kActorSpriteSectionOffset = 0x50u;
inline constexpr usize kCharSpriteSectionPaletteOffset = 0x04u;

inline constexpr usize kPaletteFadeStride = 0x10u;
inline constexpr usize kPaletteFadeFlagsOffset = 0x00u;
inline constexpr usize kPaletteFadeSavedByteOffset = 0x01u;
inline constexpr usize kPaletteFadeROffset = 0x02u;
inline constexpr usize kPaletteFadeGOffset = 0x03u;
inline constexpr usize kPaletteFadeBOffset = 0x04u;
inline constexpr usize kPaletteFadeTableIndexOffset = 0x05u;
inline constexpr usize kPaletteFadeCellIndexOffset = 0x06u;
inline constexpr usize kPaletteFadeTargetOffset = 0x08u;

inline constexpr usize kPaletteOwnerFlagsOffset = 0x24u;
inline constexpr usize kPaletteOwnerSavedByteOffset = 0x27u;
inline constexpr usize kPaletteOwnerTypeOffset = 0x28u;

inline constexpr usize kPaletteAnimStride = 0x20u;
inline constexpr usize kPaletteAnimFlagsOffset = 0x00u;
inline constexpr usize kPaletteAnimOwnerOffset = 0x18u;

inline constexpr usize kWindowTextRowStride = 0x06u;
inline constexpr usize kWindowTextRowColOffset = 0x00u;
inline constexpr usize kWindowTextRowRowOffset = 0x02u;
inline constexpr usize kWindowTextRowScaleOffset = 0x04u;

inline constexpr usize kPanelRowWindowStride = 0x06u;
inline constexpr usize kPanelRowWindowRowOffset = 0x00u;
inline constexpr usize kPanelRowWindowScaleOffset = 0x02u;

inline constexpr usize kPaletteFadeCount = 32u;
inline constexpr usize kPaletteAnimCount = 8u;
inline constexpr usize kPaletteMapRows = 4u;
inline constexpr usize kPaletteMapCols = 16u;
inline constexpr usize kAreaPaletteRows = 32u;
inline constexpr usize kAreaPaletteColors = 256u;
inline constexpr usize kAreaPaletteRowBytes = 512u;

inline constexpr u32 kAreaPaletteArenaAddr = 0x80033800u;
inline constexpr u32 kAreaPaletteWorkAddr = 0x80037800u;
inline constexpr i16 kStagePaletteY = 480;

inline constexpr u8 kPaletteFadeActive = 0x01u;
inline constexpr u8 kPaletteTypeCell = 0u;
inline constexpr u8 kPaletteTypeRow = 1u;
inline constexpr u8 kPaletteTypeCells2 = 2u;
inline constexpr u8 kPaletteTypeCells4 = 3u;
inline constexpr u8 kPaletteTypeCells8 = 4u;

inline constexpr u16 kPadUp = 0x1000u;
inline constexpr u16 kPadDown = 0x4000u;
inline constexpr usize kMenuInputConfirm = 7u;
inline constexpr usize kMenuInputCancel = 8u;

inline constexpr u16 kFrontendFlagSelection = 0x04u;
inline constexpr u16 kFrontendFlagRequestPending = 0x08u;
inline constexpr u16 kFrontendFlagAdvanceRequest = 0x40u;
inline constexpr u8 kMessageStateChoice = 4u;
inline constexpr u8 kMessageStateScrollChoice = 5u;

inline constexpr i16 kTextDialogueLineHeight = 14;
inline constexpr i16 kTextGlyphHeight = 12;
inline constexpr i32 kTextChoiceLineHeight = 13;
inline constexpr i32 kScreenHalfHeight = 120;

using VoidFn = void (*)();
using RepeatedButtonsFn = i32 (*)(u16);
using WaitMarkerFn = void (*)(i16, i16);
using CursorDrawFn = void (*)(u16, u16, i32);
using TextDrawAtFn = u8* (*)(i32, i32, u8*);
using FindCellFn = u8 (*)(u8);
using LoadImageFn = void (*)(void*, u32*);
using HostPtrFn = void* (*)(u32);

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, static_cast<const void*>(&value), sizeof(value));
}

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

inline void message_scroll_choice(u8* msg_state, u16 pad_pressed, u16 confirm_mask,
                                  RepeatedButtonsFn repeated_buttons) {
    if ((pad_pressed & confirm_mask) != 0u) {
        write_at<u8>(msg_state, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg_state, kMsgStepOffset) + 1u));
    }
    const i32 action = repeated_buttons(static_cast<u16>(pad_pressed & (kPadUp | kPadDown)));
    advance_choice_cursor(msg_state, action);
}

inline void message_update_choice_input(u8* msg_state, u8* panel_tasks, u16 pad_pressed, u16 cancel_mask,
                                        u16 confirm_mask, RepeatedButtonsFn repeated_buttons) {
    if ((pad_pressed & cancel_mask) != 0u) {
        write_at<u8>(panel_tasks + kMenuPanelStride, kMenuPanelStateOffset, 3u);
        write_at<u8>(panel_tasks, kMenuPanelStateOffset, 1u);
        write_at<u8>(msg_state, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg_state, kMsgStepOffset) + 1u));
        return;
    }
    if ((pad_pressed & confirm_mask) != 0u) {
        write_at<u8>(msg_state, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg_state, kMsgStepOffset) + 2u));
        return;
    }
    advance_choice_cursor(msg_state, repeated_buttons(pad_pressed));
}

inline void message_wait_input(u8* msg_state, u16 pad_pressed, const u8* battle_owners, WaitMarkerFn draw_marker) {
    const u16 flags = read_at<u16>(msg_state, kMsgFlagsOffset);
    if (pad_pressed != 0u || (flags & kFrontendFlagAdvanceRequest) != 0u) {
        write_at<u8>(msg_state, kMsgPhaseOffset, 0u);
        write_at<u8>(msg_state, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg_state, kMsgStepOffset) + 1u));
    }
    const i16 x = static_cast<i16>(read_at<i16>(msg_state, kMsgWinOriginXOffset) +
                                   (static_cast<i32>(battle_owners[0]) >> 1) - kTextDialogueLineHeight);
    const i16 y = static_cast<i16>(read_at<u8>(msg_state, kMsgWinCueCounterOffset) +
                                   read_at<i16>(msg_state, kMsgWinTextYOffset) + kTextGlyphHeight);
    draw_marker(x, y);
}

inline void message_phase_end(u8* msg_state, VoidFn start_request) {
    const u8 count = read_at<u8>(msg_state, kMsgCountOffset);
    write_at<u8>(msg_state, kMsgCountOffset, static_cast<u8>(count - 1u));
    if (count != 0u) {
        return;
    }
    write_at<u8>(msg_state, kMsgCountOffset, 1u);
    const u8 phase = static_cast<u8>(read_at<u8>(msg_state, kMsgPhaseOffset) + 1u);
    write_at<u8>(msg_state, kMsgPhaseOffset, phase);
    if (phase != 7u) {
        return;
    }
    const u8 state = read_at<u8>(msg_state, kMsgStateOffset);
    if (state == kMessageStateChoice || state == kMessageStateScrollChoice) {
        start_request();
        return;
    }
    write_at<u8>(msg_state, kMsgStepOffset, 0u);
    write_at<u8>(msg_state, kMsgStateOffset, 1u);
    write_at<u8>(msg_state, kMsgCountOffset, 8u);
    write_at<u8>(msg_state, kMsgWinCueCounterOffset, 0u);
    write_at<u8>(msg_state, kMsgIndexOffset, 0u);
    write_at<u8>(msg_state, kMsgPhaseOffset, 0u);
    write_at<u8*>(msg_state, kMsgEntryOffset, read_at<u8*>(msg_state, kMsgCursorOffset));
    const u16 masked = static_cast<u16>(read_at<u16>(msg_state, kMsgFlagsOffset) &
                                        ~(kFrontendFlagSelection | kFrontendFlagRequestPending));
    write_at<u16>(msg_state, kMsgFlagsOffset, masked);
}

[[nodiscard]] inline bool is_two_byte_string_control(u8 ch) noexcept {
    return ch == 4u || ch == 5u || ch == 7u || ch == 8u || ch == 9u || ch == 18u || ch == 19u;
}

inline void message_layout_choice_panel(u8* msg_state, u8* panel) noexcept {
    u8 count = 0u;
    const u8* cursor = read_at<const u8*>(msg_state, kMsgCursorOffset);
    const i8 last_row = read_at<i8>(msg_state, kMsgWinLastRowOffset);
    for (i32 row = 0; row <= last_row; ++row) {
        msg_state[kMsgChoiceRowYOffset + static_cast<usize>(row)] = count;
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
    const i32 height = static_cast<i32>(count) * kTextChoiceLineHeight;
    const u8 box_w = 220u;
    const u8 box_h = static_cast<u8>(height + 8 + last_row * 2);
    write_at<u8>(panel, kMenuPanelBoxWOffset, box_w);
    write_at<u8>(panel, kMenuPanelBoxHOffset, box_h);
    write_at<i16>(panel, kMenuPanelPosXOffset, static_cast<i16>(((box_w >> 1) + 48) * 16));
    const i16 center_y = static_cast<i16>((static_cast<i32>(box_h) >> 1) + kScreenHalfHeight);
    write_at<i16>(panel, kMenuPanelPosYOffset, static_cast<i16>((center_y - (height >> 1)) << 4));
    write_at<u16>(panel, kMenuPanelCellsOffset + 0u, 0u);
    write_at<u16>(panel, kMenuPanelCellsOffset + 2u, 0u);
    write_at<u16>(panel, kMenuPanelCellsOffset + 4u, static_cast<u16>((box_w * 16) / 5));
    write_at<u16>(panel, kMenuPanelCellsOffset + 6u, static_cast<u16>((box_h * 16) / 5));
    write_at<u16>(panel, kMenuPanelCellsOffset + 8u, 48u);
    write_at<i16>(panel, kMenuPanelCellsOffset + 10u, static_cast<i16>(kScreenHalfHeight - (height + last_row) / 2));
    const u8 base_y = static_cast<u8>((kScreenHalfHeight + 4) - (height + last_row) / 2);
    for (i32 i = 0; i <= last_row; ++i) {
        const usize slot = kMsgChoiceRowYOffset + static_cast<usize>(i);
        msg_state[slot] = static_cast<u8>(base_y + msg_state[slot] * kTextChoiceLineHeight + i * 2);
    }
}

inline void message_draw_preset_rows(const u8* msg_state, const u8* panel, const u8* layouts, TextDrawAtFn draw_text) {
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
        const i32 x = (col_off + (read_at<i16>(panel, kMenuPanelPosXOffset) >> 4)) & 0xFFFF;
        const i32 y = (row_off + (read_at<i16>(panel, kMenuPanelPosYOffset) >> 4) + scale * i) & 0xFFFF;
        cursor = draw_text(x, y, cursor);
    }
}

inline void message_draw_text_rows(const u8* msg_state, TextDrawAtFn draw_text) {
    const i8 last_row = read_at<i8>(msg_state, kMsgWinLastRowOffset);
    u8* cursor = read_at<u8*>(msg_state, kMsgCursorOffset);
    for (i32 i = 0; i <= last_row; ++i) {
        cursor = draw_text(58, msg_state[kMsgChoiceRowYOffset + static_cast<usize>(i)], cursor);
    }
}

inline void message_draw_preset_cursor(const u8* msg_state, const u8* panel, const u8* row_offsets,
                                       CursorDrawFn draw_cursor) {
    const u8 index = read_at<u8>(msg_state, kMsgWinPanelIndexOffset);
    const u8* entry = row_offsets + static_cast<usize>(index) * kPanelRowWindowStride;
    const i32 row_delta =
        read_at<i16>(entry, kPanelRowWindowScaleOffset) * read_at<i8>(msg_state, kMsgWinSelectionOffset);
    const u16 x = static_cast<u16>((read_at<i16>(panel, kMenuPanelPosXOffset) >> 4) + 4);
    const u16 y = static_cast<u16>((read_at<i16>(panel, kMenuPanelPosYOffset) >> 4) +
                                   read_at<i16>(entry, kPanelRowWindowRowOffset) + row_delta);
    draw_cursor(x, y, 0);
}

inline void message_draw_choice_cursor(const u8* msg_state, const u8* panel, CursorDrawFn draw_cursor) {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    const u16 x = static_cast<u16>((read_at<i16>(panel, kMenuPanelPosXOffset) >> 4) + 4);
    const u16 y = msg_state[kMsgChoiceRowYOffset + static_cast<usize>(sel)];
    draw_cursor(x, y, 0);
}

inline void message_answer_set(u8* msg_state, const u16* answer_messages, u8 row) noexcept {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    write_at<u16>(msg_state, kMsgRequestOffset, answer_messages[row + sel]);
}

inline void message_answer_set_yes_no(u8* msg_state, const u16* answer_messages, i8* yes_no_cursor) noexcept {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    write_at<u16>(msg_state, kMsgRequestOffset, answer_messages[sel]);
    if (sel == 0) {
        *yes_no_cursor = 1;
    } else if (sel == 1) {
        *yes_no_cursor = 0;
    }
}

inline void message_answer_set_delay(u8* msg_state, const u16* answer_messages, u8* script_vars, u8 row, u8 delay0,
                                     u8 delay1) noexcept {
    const i8 sel = read_at<i8>(msg_state, kMsgWinSelectionOffset);
    write_at<u16>(msg_state, kMsgRequestOffset, answer_messages[row + sel]);
    if (sel == 0) {
        script_vars[0] = delay0;
    } else if (sel == 1) {
        script_vars[0] = delay1;
    }
}

inline void palette_load_actor(const u8* self, u8* dest, i32 field, u8& pending) noexcept {
    const auto* section = read_at<const u8*>(self, kActorSpriteSectionOffset);
    const u8* table = section + read_at<u32>(section, kCharSpriteSectionPaletteOffset);
    const u8* src = table + read_at<u32>(table, static_cast<usize>(field & 0xFF) * 4u);
    u8* second = dest + 0x4000u;
    for (usize i = 0u; i < 32u; ++i) {
        const u16 color = read_at<u16>(src, i * 2u);
        write_at<u16>(dest, i * 2u, color);
        write_at<u16>(second, i * 2u, color);
    }
    pending = 1u;
}

inline void palette_upload(u8& pending, HostPtrFn host_ptr, LoadImageFn load_image) {
    if (pending != 0u) {
        i16 rect[4]{0, kStagePaletteY, static_cast<i16>(kAreaPaletteColors), static_cast<i16>(kAreaPaletteRows)};
        load_image(rect, static_cast<u32*>(host_ptr(kAreaPaletteWorkAddr)));
        pending = 0u;
    }
}

inline void palette_reset(HostPtrFn host_ptr) noexcept {
    auto* arena = static_cast<u8*>(host_ptr(kAreaPaletteArenaAddr));
    auto* dest = static_cast<u8*>(host_ptr(kAreaPaletteWorkAddr));
    for (usize row = kAreaPaletteRows - 4u; row < kAreaPaletteRows; ++row) {
        std::memset(arena + row * kAreaPaletteRowBytes, 0, kAreaPaletteRowBytes);
    }
    std::memcpy(dest, arena, kAreaPaletteRows * kAreaPaletteRowBytes);
}

inline void palette_copy(i32 slot, u8& pending, HostPtrFn host_ptr) noexcept {
    const auto* src = static_cast<const u8*>(host_ptr(kAreaPaletteArenaAddr));
    auto* dst = static_cast<u8*>(host_ptr(kAreaPaletteWorkAddr));
    const usize byte_off = static_cast<usize>(slot & 0xFF) * kAreaPaletteRowBytes;
    std::memcpy(dst + byte_off, src + byte_off, kAreaPaletteRowBytes);
    pending = 1u;
}

inline void palette_reset_fades(u8* fades, u8* palette_cells) noexcept {
    for (usize i = 0u; i < kPaletteFadeCount; ++i) {
        write_at<u8>(fades + i * kPaletteFadeStride, kPaletteFadeFlagsOffset, 0u);
    }
    std::memset(palette_cells, 0xFF, kPaletteMapRows * kPaletteMapCols);
}

inline void palette_free_slot(u8* anims, i32 slot) noexcept {
    u8* entry = anims + static_cast<usize>(slot & 0xFF) * kPaletteAnimStride;
    if ((read_at<u8>(entry, kPaletteAnimFlagsOffset) & 0x01u) != 0u) {
        write_at<u8>(entry, kPaletteAnimFlagsOffset, 0u);
    }
}

inline void palette_free_slot_owner(u8* anims, const void* owner) noexcept {
    for (usize i = 0u; i < kPaletteAnimCount; ++i) {
        const auto* key = read_at<const void*>(anims + i * kPaletteAnimStride, kPaletteAnimOwnerOffset);
        if (key == owner) {
            palette_free_slot(anims, static_cast<i32>(i));
        }
    }
}

inline void palette_free_all_slots(u8* anims) noexcept {
    for (usize i = 0u; i < kPaletteAnimCount; ++i) {
        palette_free_slot(anims, static_cast<i32>(i));
    }
}

[[nodiscard]] inline usize palette_span_for_mode(u8 mode) noexcept {
    switch (mode) {
    case kPaletteTypeRow:
        return 16u;
    case kPaletteTypeCells8:
        return 8u;
    case kPaletteTypeCells4:
        return 4u;
    case kPaletteTypeCells2:
        return 2u;
    case kPaletteTypeCell:
        return 1u;
    default:
        return 0u;
    }
}

[[nodiscard]] inline u8 palette_mark_cells(u8* palette_cells, const u8* scratchpad, u8 mode, u8 value, u8 search,
                                           FindCellFn find_free, FindCellFn find_used) {
    const u8 result = search != 0u ? find_free(mode) : find_used(value);
    const u8 fill = search != 0u ? value : 0xFFu;
    if (result == 0xFFu) {
        return result;
    }
    const usize row = scratchpad[0];
    const usize col = scratchpad[1];
    const usize span = palette_span_for_mode(mode);
    std::memset(palette_cells + row * kPaletteMapCols + col, fill, span);
    return result;
}

[[nodiscard]] inline i32 palette_alloc_fade(u8* fades, u8* owner, i32 r, i32 g, i32 b, i32 fade_flags,
                                            u8 (*mark_cells)(u8, u8, u8)) {
    const u8 base_flags = static_cast<u8>(fade_flags * 2 + 0x41);
    const u8 type = read_at<u8>(owner, kPaletteOwnerTypeOffset);
    const bool lock = type == kPaletteTypeCell && (read_at<u8>(owner, kPaletteOwnerFlagsOffset) & 0x04u) == 0u;
    for (usize slot = 0u; slot < kPaletteFadeCount; ++slot) {
        u8* entry = fades + slot * kPaletteFadeStride;
        if ((read_at<u8>(entry, kPaletteFadeFlagsOffset) & kPaletteFadeActive) != 0u) {
            continue;
        }
        write_at<u8>(entry, kPaletteFadeFlagsOffset, lock ? static_cast<u8>(base_flags | 0x80u) : base_flags);
        const u8 slot_u8 = static_cast<u8>(slot);
        write_at<u8>(entry, kPaletteFadeCellIndexOffset, mark_cells(type, slot_u8, 1u));
        write_at<u8>(entry, kPaletteFadeSavedByteOffset, read_at<u8>(owner, kPaletteOwnerSavedByteOffset));
        write_at<u8*>(entry, kPaletteFadeTargetOffset, owner);
        write_at<i8>(entry, kPaletteFadeROffset, static_cast<i8>(r));
        write_at<i8>(entry, kPaletteFadeGOffset, static_cast<i8>(g));
        write_at<i8>(entry, kPaletteFadeBOffset, static_cast<i8>(b));
        write_at<u8>(entry, kPaletteFadeTableIndexOffset, type);
        return static_cast<i32>(slot_u8);
    }
    return 0xFF;
}

inline void palette_free_fade(u8* fades, u8 index, u8 (*mark_cells)(u8, u8, u8)) {
    u8* entry = fades + static_cast<usize>(index) * kPaletteFadeStride;
    const u8 flags = read_at<u8>(entry, kPaletteFadeFlagsOffset);
    if ((flags & kPaletteFadeActive) == 0u) {
        return;
    }
    auto* target = read_at<u8*>(entry, kPaletteFadeTargetOffset);
    if ((flags & 0x80u) != 0u) {
        write_at<u8>(target, kPaletteOwnerFlagsOffset,
                     static_cast<u8>(read_at<u8>(target, kPaletteOwnerFlagsOffset) & 0xFBu));
    }
    const u8 saved = read_at<u8>(entry, kPaletteFadeSavedByteOffset);
    write_at<u8>(entry, kPaletteFadeFlagsOffset, 0u);
    write_at<u8>(target, kPaletteOwnerSavedByteOffset, saved);
    (void)mark_cells(read_at<u8>(entry, kPaletteFadeTableIndexOffset), index, 0u);
}

inline void palette_free_fade_target(u8* fades, const void* owner, u8 (*mark_cells)(u8, u8, u8)) {
    for (usize i = 0u; i < kPaletteFadeCount; ++i) {
        const auto* target = read_at<const void*>(fades + i * kPaletteFadeStride, kPaletteFadeTargetOffset);
        if (target == owner) {
            palette_free_fade(fades, static_cast<u8>(i), mark_cells);
        }
    }
}

} // namespace bof3::ui_palette_ops
