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

[[nodiscard]] usize previous_character(StrView name) noexcept {
    usize i = name.size() - 1u;
    while (i > 0u && (static_cast<u8>(name[i]) & 0xc0u) == 0x80u) --i;
    return i;
}

[[nodiscard]] Str preview(StrView name) {
    usize i = name.size();
    for (usize n = 0; n < 21u && i > 0u; ++n) i = previous_character(name.substr(0u, i));
    return i == 0u ? Str{name} : "..." + Str{name.substr(i)};
}

[[nodiscard]] f32 grid_cell_x(u32 col) noexcept {
    return 28.0f + static_cast<f32>(col) * 20.0f + (col >= 5u ? 8.0f : 0.0f) + (col >= 10u ? 8.0f : 0.0f);
}

} // namespace

void NameEntry::reset(Str initial_name) {
    draft_ = initial_name.empty() ? Str("Ryu") : std::move(initial_name);
    col_ = 0u;
    row_ = 0u;
    replace_ = true;
}

NameEntryResult NameEntry::tick(u32 repeated, u32 pressed, Str& hero_name) {
    using namespace engine::sim;

    const auto commit_name = [&]() -> NameEntryResult {
        while (!draft_.empty() && draft_.back() == ' ') draft_.pop_back();
        hero_name = draft_.empty() ? Str("Ryu") : draft_;
        return NameEntryResult::Confirmed;
    };

    if ((pressed & HostInputMenu) != 0u) return commit_name();

    if ((pressed & HostInputAuxNorth) != 0u) {
        if (!draft_.empty()) draft_.resize(previous_character(draft_));
        replace_ = false;
        return NameEntryResult::Active;
    }

    if ((pressed & HostInputCancel) != 0u) {
        if (!draft_.empty()) {
            draft_.resize(previous_character(draft_));
            replace_ = false;
            return NameEntryResult::Active;
        }
        return NameEntryResult::Cancelled;
    }

    if ((repeated & HostInputUp) != 0u) {
        row_ = (row_ + kRows - 1u) % kRows;
        if (row_ >= 3u && col_ == 11u) col_ = 10u;
    }
    if ((repeated & HostInputDown) != 0u) {
        row_ = (row_ + 1u) % kRows;
        if (row_ >= 3u && col_ == 11u) col_ = 10u;
    }
    if ((repeated & HostInputLeft) != 0u) {
        const u32 max_col = row_ >= 3u ? 11u : kColumns;
        col_ = (col_ + max_col - 1u) % max_col;
    }
    if ((repeated & HostInputRight) != 0u) {
        const u32 max_col = row_ >= 3u ? 11u : kColumns;
        col_ = (col_ + 1u) % max_col;
    }

    if ((pressed & HostInputConfirm) == 0u) return NameEntryResult::Active;

    if (col_ < 10u || row_ < 3u) {
        const char ch = kGrid[row_][col_];
        if (ch != ' ') {
            if (replace_) draft_.clear();
            draft_.push_back(ch);
            replace_ = false;
        }
        return NameEntryResult::Active;
    }

    if (row_ == 3u) {
        if (!draft_.empty() && draft_.back() != ' ') draft_.push_back(' ');
        replace_ = false;
        return NameEntryResult::Active;
    }
    if (row_ == 4u) {
        if (!draft_.empty()) draft_.resize(previous_character(draft_));
        replace_ = false;
        return NameEntryResult::Active;
    }
    if (row_ == 5u) {
        draft_.clear();
        return NameEntryResult::Cancelled;
    }
    return commit_name();
}

void NameEntry::render(engine::sim::RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art,
                       f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    frame.status_banner = draft_;
    draw_menu_backdrop(frame, art, ratio, 9u);

    const PsxCanvas c = make_psx_canvas(ratio);

    // Top default-name banner.
    draw_panel_box(frame, art, ratio, c.x(34.0f), c.y(18.0f), c.w(252.0f), c.h(16.0f), 10u, false);
    label(frame, c.x(38.0f), c.y(20.0f), c.h(12.0f), "Default name: Ryu", Vec4{1.0f}, 20u);

    // Left member portrait and active name field.
    draw_window_art(frame, art, ratio, c.x(35.0f), c.y(46.0f), c.w(125.0f), c.h(47.0f), 10u, true);
    draw_portrait_art(frame, art, ratio, 0u, c.x(38.0f), c.y(45.0f), c.h(48.0f), 15u);
    label(frame, c.x(91.0f), c.y(56.0f), c.h(10.0f), "NAME", Vec4{1.0f, 0.72f, 0.45f, 1.0f}, 20u);
    label(frame, c.x(91.0f), c.y(68.0f), c.h(12.0f), preview(draft_), Vec4{1.0f}, 20u);
    const f32 ul_x = 91.0f + static_cast<f32>(std::min<usize>(draft_.size(), 6u)) * 8.0f;
    rect(frame, c.x(ul_x), c.y(81.0f), c.w(8.0f), c.h(1.0f), Vec4{1.0f}, 16u);

    // Right control legend and child Ryu preview inset.
    draw_window_art(frame, art, ratio, c.x(171.0f), c.y(46.0f), c.w(120.0f), c.h(47.0f), 10u, true);
    for (u32 i = 0u; i < 5u; ++i) {
        label(frame, c.x(178.0f), c.y(48.5f + static_cast<f32>(i) * 8.4f), c.h(7.0f), kLegend[i], Vec4{1.0f}, 20u);
    }
    rect(frame, c.x(248.0f), c.y(49.0f), c.w(36.0f), c.h(40.0f), Vec4{0.08f, 0.07f, 0.06f, 0.88f}, 12u);
    if (frame.sprites.size() > 27u && frame.sprites[27u].height > 0u) {
        draw_sprite(frame, frame.sprites[27u], {c.x(266.0f), c.y(86.0f)}, c.h(34.0f), ratio, false, 15u);
    }

    // 7x12 retail character and command grid.
    draw_window_art(frame, art, ratio, c.x(24.0f), c.y(103.0f), c.w(272.0f), c.h(123.0f), 10u, true);
    for (u32 r = 0u; r < kRows; ++r) {
        const f32 cy = 109.0f + static_cast<f32>(r) * 14.0f;
        for (u32 col = 0u; col < kColumns; ++col) {
            const f32 cx = grid_cell_x(col);
            if (r >= 3u && col == 10u) {
                const Vec4 color = r <= 4u ? Vec4{1.0f, 0.92f, 0.35f, 1.0f} : Vec4{0.92f, 0.42f, 0.36f, 1.0f};
                label(frame, c.x(cx), c.y(cy), c.h(12.0f), kRowCommands[r - 3u], color, 20u);
                continue;
            }
            if (r >= 3u && col == 11u) continue;
            const char ch = kGrid[r][col];
            if (ch != ' ') {
                const Str glyph(1u, ch);
                label(frame, c.x(cx), c.y(cy), c.h(12.0f), glyph, Vec4{1.0f}, 20u);
            }
        }
    }

    const f32 cur_x = grid_cell_x(col_);
    const f32 cur_y = 109.0f + static_cast<f32>(row_) * 14.0f;
    draw_cursor_art(frame, art, ratio, c.x(cur_x - 20.0f), c.y(cur_y + 2.0f), c.h(12.0f), 16u);
}

} // namespace bof3
