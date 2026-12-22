#pragma once

#include <bof3/domain/ui/memory_layout.hpp>

#include <utility>

namespace bof3::domain::ui {

inline constexpr u8 kItemCategoryVital = 4u;
inline constexpr u8 kInvSlotsPerCategory = 128u;
inline constexpr u8 kInvVitalItemSlots = 32u;
inline constexpr u8 kMenuLabelLength = 16u;
inline constexpr u8 kUISpriteAltPage = 1u;
inline constexpr u8 kUISpriteFrameTopEdge = 1u;
inline constexpr u8 kUISpriteFrameLeftEdge = 4u;
inline constexpr u8 kUISpriteListRightTop = 22u;
inline constexpr u8 kUISpriteListRightEdge = 23u;
inline constexpr u8 kUISpriteListBottomRight = 24u;
inline constexpr u8 kUISpriteListBottomLeft = 25u;
inline constexpr u8 kUISpriteListBottomEdge = 26u;
inline constexpr u8 kUISpriteListBottomJoin = 27u;
inline constexpr u8 kUISpriteListCountEdge = 28u;
inline constexpr u8 kUISpriteListCountRight = 29u;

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
        ctx.draw_sprite(static_cast<i16>(px + (i + 5) * 8), py, kUISpriteFrameTopEdge, kUISpriteAltPage);
    }
    for (i16 i = 0; i < 15; ++i) {
        ctx.draw_sprite(px, static_cast<i16>(py + (i + 3) * 8), kUISpriteFrameLeftEdge, kUISpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 144), static_cast<i16>(py + 24), kUISpriteListRightTop, kUISpriteAltPage);
    for (i16 i = 0; i < 12; ++i) {
        ctx.draw_sprite(static_cast<i16>(px + 144), static_cast<i16>(py + (i + 5) * 8), kUISpriteListRightEdge,
                        kUISpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 144), static_cast<i16>(py + 136), kUISpriteListBottomRight, kUISpriteAltPage);
    ctx.draw_sprite(px, static_cast<i16>(py + 144), kUISpriteListBottomLeft, kUISpriteAltPage);
    for (i16 i = 0; i < 9; ++i) {
        ctx.draw_sprite(static_cast<i16>(px + (i + 1) * 8), static_cast<i16>(py + 144), kUISpriteListBottomEdge,
                        kUISpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 80), static_cast<i16>(py + 144), kUISpriteListBottomJoin, kUISpriteAltPage);
    for (i16 i = 0; i < 6; ++i) {
        ctx.draw_sprite(static_cast<i16>(px + (i + 11) * 8), static_cast<i16>(py + 144), kUISpriteListCountEdge,
                        kUISpriteAltPage);
    }
    ctx.draw_sprite(static_cast<i16>(px + 136), static_cast<i16>(py + 144), kUISpriteListCountRight, kUISpriteAltPage);
}

inline void draw_item_list_row(const ItemListContext& ctx, i16 px, i16 y, u8 group, u8 dimmed, i32 slot, u8 item_id,
                               u8 qty) {
    u8* const task = ctx.task;
    const i32 blocked =
        (dimmed != 0u ||
         (ctx.item_passes_test(task[kPanelItemTypeOffset], ctx.party_char_id, group, item_id) & 0xFF) == 0)
            ? 1
            : 0;
    const bool selected = std::cmp_equal(slot, task[kPanelFlagsOffset]);
    const auto shade = static_cast<u8>(selected ? 2 : ((-blocked) & 7));
    const i32 amount = (group != kItemCategoryVital) ? qty : 1;
    if (selected || std::cmp_equal(slot, task[kPanelItemCursorOffset])) {
        if (shade != 7u) {
            ctx.draw_item_row(static_cast<i16>(px + 7), y + 26, 7u, group, item_id, amount, 1);
        }
        ctx.draw_item_row(static_cast<i16>(px + 7), y + 24, shade, group, item_id, amount, blocked);
        return;
    }
    ctx.draw_item_row(static_cast<i16>(px + 7), y + 26, shade, group, item_id, amount, blocked);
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
        if (*src != 0u) {
            draw_item_list_row(ctx, px, y, group, dimmed, static_cast<i32>(task[kPanelItemFirstOffset]) + i, *src,
                               *qty);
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
    ctx.draw_sprite_run(px, py, ((tabs & 2u) != 0u) ? ctx.line1_flag_run : ctx.line1_run, kUISpriteAltPage);
    ctx.draw_sprite_run(px, py, ((tabs & 1u) != 0u) ? ctx.line2_flag_run : ctx.line2_run, kUISpriteAltPage);
    write_at<u16>(task, kPanelListTabsOffset, ((tabs & 0xF0u) == 0u) ? 0u : static_cast<u16>(tabs - 0x10u));
    draw_item_list_frame(ctx, px, py);
    ctx.draw_scrollbar(ctx.category_ids[group], task[kPanelItemFirstOffset], static_cast<i16>(px + 144),
                       static_cast<i16>(py + 24), 9u, cap, 0x74u);
}

} // namespace bof3::domain::ui
