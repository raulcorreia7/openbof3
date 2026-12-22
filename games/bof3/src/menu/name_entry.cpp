#include "menu/name_entry.hpp"

#include "ui/canvas.hpp"

#include <algorithm>
#include <array>

namespace bof3 {

namespace {

// Retail 7x12 PlayStation name entry layout (rows 3..6 cols 10..11 hold wide command cells).
constexpr const char* kGrid[] = {
    "ABCDEFGHIJ!?", "KLMNOPQRST-,", "UVWXYZ    . ", "abcdefghij  ", "klmnopqrst  ", "uvwxyz      ", "0123456789  ",
};
constexpr const char* kRowCommands[] = {"Next", "Back", "Quit", "Start"};
constexpr const char* kLegend[] = {"X ... OK", "A ... Del", "O ... Next", "B ... Back", "ST .. Start"};
constexpr u8 kUtf8ContMask = 0xC0u;
constexpr u8 kUtf8ContPrefix = 0x80u;
constexpr usize kMaxNamePreviewChars = 21u;
constexpr usize kUnderlineMaxChars = 6u;
constexpr u32 kCommandRowStart = 3u;
constexpr u32 kCommandRowBack = 4u;
constexpr u32 kCommandRowQuit = 5u;
constexpr u32 kCommandColStart = 10u;
constexpr u32 kCommandColMax = 11u;
constexpr u32 kLegendCount = 5u;
constexpr usize kChildRyuSpriteIndex = 27u;
constexpr u32 kBackdropLayer = 9u;
constexpr u32 kWindowLayer = 10u;
constexpr u32 kPreviewBoxLayer = 12u;
constexpr u32 kPortraitLayer = 15u;
constexpr u32 kCursorLayer = 16u;
constexpr u32 kTextLayer = 20u;
constexpr f32 kGridOriginX = 28.0f;
constexpr f32 kGridCellWidth = 20.0f;
constexpr f32 kGridGapWidth = 8.0f;
constexpr u32 kGridFirstGapCol = 5u;
constexpr f32 kGridOriginY = 109.0f;
constexpr f32 kGridRowHeight = 14.0f;
constexpr f32 kFontHeight = 12.0f;

[[nodiscard]] usize previous_character(StrView name) noexcept {
    usize i = name.size() - 1u;
    while (i > 0u && (static_cast<u8>(name[i]) & kUtf8ContMask) == kUtf8ContPrefix) --i;
    return i;
}

[[nodiscard]] Str preview(StrView name) {
    usize i = name.size();
    for (usize n = 0; n < kMaxNamePreviewChars && i > 0u; ++n) i = previous_character(name.substr(0u, i));
    return i == 0u ? Str{name} : "..." + Str{name.substr(i)};
}

[[nodiscard]] f32 grid_cell_x(u32 col) noexcept {
    const f32 gap1 = col >= kGridFirstGapCol ? kGridGapWidth : 0.0f;
    const f32 gap2 = col >= kCommandColStart ? kGridGapWidth : 0.0f;
    return kGridOriginX + static_cast<f32>(col) * kGridCellWidth + gap1 + gap2;
}

void move_grid_cursor(u32 repeated, u32 rows, u32 cols, u32& row, u32& col) noexcept {
    using namespace sim;
    if ((repeated & HostInputUp) != 0u) row = (row + rows - 1u) % rows;
    if ((repeated & HostInputDown) != 0u) row = (row + 1u) % rows;
    if (row >= kCommandRowStart && col == kCommandColMax) col = kCommandColStart;

    const u32 max_col = row >= kCommandRowStart ? kCommandColMax : cols;
    if ((repeated & HostInputLeft) != 0u) col = (col + max_col - 1u) % max_col;
    if ((repeated & HostInputRight) != 0u) col = (col + 1u) % max_col;
}

[[nodiscard]] NameEntryResult commit_draft(Str& draft, Str& hero_name) {
    while (!draft.empty() && draft.back() == ' ') draft.pop_back();
    hero_name = draft.empty() ? Str("Ryu") : draft;
    return NameEntryResult::Confirmed;
}

[[nodiscard]] NameEntryResult apply_confirm_cell(u32 row, u32 col, Str& draft, bool& replace, Str& hero_name) {
    if (col < kCommandColStart || row < kCommandRowStart) {
        const char ch = kGrid[row][col];
        if (ch != ' ') {
            if (replace) draft.clear();
            draft.push_back(ch);
            replace = false;
        }
        return NameEntryResult::Active;
    }
    if (row == kCommandRowStart) {
        if (!draft.empty() && draft.back() != ' ') draft.push_back(' ');
        replace = false;
        return NameEntryResult::Active;
    }
    if (row == kCommandRowBack) {
        if (!draft.empty()) draft.resize(previous_character(draft));
        replace = false;
        return NameEntryResult::Active;
    }
    if (row == kCommandRowQuit) {
        draft.clear();
        return NameEntryResult::Cancelled;
    }
    return commit_draft(draft, hero_name);
}

} // namespace

void NameEntry::reset(Str initial_name) {
    draft_ = initial_name.empty() ? Str("Ryu") : std::move(initial_name);
    col_ = 0u;
    row_ = 0u;
    replace_ = true;
}

NameEntryResult NameEntry::tick(u32 repeated, u32 pressed, Str& hero_name) {
    using namespace sim;
    if ((pressed & HostInputMenu) != 0u) return commit_draft(draft_, hero_name);
    if ((pressed & HostInputAuxNorth) != 0u) {
        if (!draft_.empty()) draft_.resize(previous_character(draft_));
        replace_ = false;
        return NameEntryResult::Active;
    }
    if ((pressed & HostInputCancel) != 0u) {
        if (draft_.empty()) return NameEntryResult::Cancelled;
        draft_.resize(previous_character(draft_));
        replace_ = false;
        return NameEntryResult::Active;
    }
    move_grid_cursor(repeated, kRows, kColumns, row_, col_);
    if ((pressed & HostInputConfirm) == 0u) return NameEntryResult::Active;
    return apply_confirm_cell(row_, col_, draft_, replace_, hero_name);
}

void NameEntry::render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    frame.status_banner = draft_;
    draw_menu_backdrop(frame, art, ratio, kBackdropLayer);

    const ViewportCanvas c = MakeViewportCanvas(ratio);

    // Top default-name banner.
    draw_panel_box(frame, art, ratio, c.x(34.0f), c.y(18.0f), c.w(252.0f), c.h(16.0f), kWindowLayer, false);
    label(frame, c.x(38.0f), c.y(20.0f), c.h(kFontHeight), "Default name: Ryu", Vec4{1.0f}, kTextLayer);

    // Left member portrait and active name field.
    draw_window_art(frame, art, ratio, c.x(35.0f), c.y(46.0f), c.w(125.0f), c.h(47.0f), kWindowLayer, true);
    draw_portrait_art(frame, art, ratio, 0u, c.x(38.0f), c.y(45.0f), c.h(48.0f), kPortraitLayer);
    label(frame, c.x(91.0f), c.y(56.0f), c.h(10.0f), "NAME", Vec4{1.0f, 0.72f, 0.45f, 1.0f}, kTextLayer);
    label(frame, c.x(91.0f), c.y(68.0f), c.h(kFontHeight), preview(draft_), Vec4{1.0f}, kTextLayer);
    const f32 ul_x = 91.0f + static_cast<f32>(std::min<usize>(draft_.size(), kUnderlineMaxChars)) * 8.0f;
    rect(frame, c.x(ul_x), c.y(81.0f), c.w(8.0f), c.h(1.0f), Vec4{1.0f}, kCursorLayer);

    // Right control legend and child Ryu preview inset.
    draw_window_art(frame, art, ratio, c.x(171.0f), c.y(46.0f), c.w(120.0f), c.h(47.0f), kWindowLayer, true);
    for (u32 i = 0u; i < kLegendCount; ++i) {
        label(frame, c.x(178.0f), c.y(48.5f + static_cast<f32>(i) * 8.4f), c.h(7.0f), kLegend[i], Vec4{1.0f},
              kTextLayer);
    }
    rect(frame, c.x(248.0f), c.y(49.0f), c.w(36.0f), c.h(40.0f), Vec4{0.08f, 0.07f, 0.06f, 0.88f}, kPreviewBoxLayer);
    if (frame.sprites.size() > kChildRyuSpriteIndex && frame.sprites[kChildRyuSpriteIndex].height > 0u) {
        draw_sprite(frame, frame.sprites[kChildRyuSpriteIndex], {c.x(266.0f), c.y(86.0f)}, c.h(34.0f), ratio, false,
                    kPortraitLayer);
    }

    // 7x12 retail character and command grid.
    draw_window_art(frame, art, ratio, c.x(24.0f), c.y(103.0f), c.w(272.0f), c.h(123.0f), kWindowLayer, true);
    for (u32 r = 0u; r < kRows; ++r) {
        const f32 cy = kGridOriginY + static_cast<f32>(r) * kGridRowHeight;
        for (u32 col = 0u; col < kColumns; ++col) {
            const f32 cx = grid_cell_x(col);
            if (r >= kCommandRowStart && col == kCommandColStart) {
                const Vec4 color =
                    r <= kCommandRowBack ? Vec4{1.0f, 0.92f, 0.35f, 1.0f} : Vec4{0.92f, 0.42f, 0.36f, 1.0f};
                label(frame, c.x(cx), c.y(cy), c.h(kFontHeight), kRowCommands[r - kCommandRowStart], color, kTextLayer);
                continue;
            }
            if (r >= kCommandRowStart && col == kCommandColMax) continue;
            const char ch = kGrid[r][col];
            if (ch != ' ') {
                const Str glyph(1u, ch);
                label(frame, c.x(cx), c.y(cy), c.h(kFontHeight), glyph, Vec4{1.0f}, kTextLayer);
            }
        }
    }

    const f32 cur_x = grid_cell_x(col_);
    const f32 cur_y = kGridOriginY + static_cast<f32>(row_) * kGridRowHeight;
    draw_cursor_art(frame, art, ratio, c.x(cur_x - kGridCellWidth), c.y(cur_y + 2.0f), c.h(kFontHeight), kCursorLayer);
}

} // namespace bof3
