#include "name_entry.hpp"

#include <bof3/content.hpp>

#include "draw.hpp"
#include "session.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <array>

namespace bof3 {
namespace {
// Retail 7x12 PlayStation name entry layout (rows 3..6 cols 10..11 hold wide command cells).
constexpr auto kGrid = std::to_array<StrView>({
    "ABCDEFGHIJ!?",
    "KLMNOPQRST-,",
    "UVWXYZ    . ",
    "abcdefghij  ",
    "klmnopqrst  ",
    "uvwxyz      ",
    "0123456789  ",
});
constexpr auto kRowCommands = std::to_array<StrView>({"Next", "Back", "Quit", "Start"});
constexpr auto kLegend = std::to_array<StrView>({"X ... OK", "A ... Del", "O ... Next", "B ... Back", "ST .. Start"});

usize count(const Session& game) {
    return game.roster.active.size() + game.roster.reserve.size();
}

entt::entity actor(const Session& game, usize index) {
    const auto& active = game.roster.active;
    return index < active.size() ? active[index] : game.roster.reserve.at(index - active.size());
}

usize shift(usize current, usize length, bool previous) {
    if (previous) return current == 0 ? length - 1 : current - 1;
    return (current + 1) % length;
}

usize previous_character(StrView name) {
    usize i = name.size() - 1;
    while (i && (static_cast<u8>(name[i]) & 0xc0u) == 0x80u) --i;
    return i;
}

Str preview(StrView name) {
    usize i = name.size();
    for (usize n = 0; n < 21 && i > 0; ++n) i = previous_character(name.substr(0, i));
    return i == 0 ? Str{name} : "..." + Str{name.substr(i)};
}

f32 grid_cell_x(usize col) noexcept {
    return 28.0f + static_cast<f32>(col) * 20.0f + (col >= 5u ? 8.0f : 0.0f) + (col >= 10u ? 8.0f : 0.0f);
}
} // namespace

StrView hero_name(const Session& game) {
    for (usize i = 0; i < count(game); ++i) {
        const auto* member = game.world.registry().try_get<MemberName>(actor(game, i));
        if (!member) continue;
        if (member->name == "Ryu") return member->display();
        if (member->name == "Whelp" && !member->alias.empty()) return member->alias;
    }
    return "Ryu";
}

void NameEntry::open([[maybe_unused]] const Session& game) {
    *this = {};
}

void NameEntry::open_new_game([[maybe_unused]] const Session& game) {
    *this = {};
    new_game_ = true;
    editing_ = true;
}

NameResult NameEntry::step(Session& game, u32 keys) {
    using namespace engine::sim;
    const auto size = count(game);
    if (member_ >= size) return NameResult::Cancelled;
    if (!editing_) {
        if (keys & HostInputCancel) return NameResult::Cancelled;
        if (keys & (HostInputLeft | HostInputRight | HostInputUp | HostInputDown)) {
            member_ = shift(member_, size, (keys & (HostInputLeft | HostInputUp)) != 0);
            return NameResult::Active;
        }
        auto* member = game.world.registry().try_get<MemberName>(actor(game, member_));
        if (!member) return NameResult::Cancelled;
        if (keys & HostInputConfirm) {
            editing_ = true;
            replace_ = true;
            draft_ = member->display();
            row_ = column_ = 0;
        }
        return NameResult::Active;
    }

    auto* member = game.world.registry().try_get<MemberName>(actor(game, member_));
    if (!member) return NameResult::Cancelled;

    const auto commit_name = [&]() -> NameResult {
        while (!draft_.empty() && draft_.back() == ' ') draft_.pop_back();
        if (draft_.empty()) {
            if (new_game_) {
                member->alias.clear();
                return NameResult::Confirmed;
            }
            return NameResult::Active;
        }
        if (draft_ == member->name || (new_game_ && draft_ == "Ryu"))
            member->alias.clear();
        else
            member->alias = draft_;
        if (new_game_) return NameResult::Confirmed;
        editing_ = false;
        return NameResult::Active;
    };

    if (keys & HostInputMenu) return commit_name();
    if (keys & HostInputAuxNorth) {
        if (!draft_.empty()) draft_.resize(previous_character(draft_));
        replace_ = false;
        return NameResult::Active;
    }
    if (keys & HostInputCancel) {
        if (new_game_) {
            if (!draft_.empty()) {
                draft_.resize(previous_character(draft_));
                replace_ = false;
                return NameResult::Active;
            }
            return NameResult::Cancelled;
        }
        editing_ = false;
        draft_.clear();
        return NameResult::Active;
    }

    if (keys & (HostInputUp | HostInputDown)) {
        row_ = shift(row_, kGrid.size(), (keys & HostInputUp) != 0);
        if (row_ >= 3u && column_ == 11u) column_ = 10u;
    }
    if (keys & (HostInputLeft | HostInputRight)) {
        const usize max_col = row_ >= 3u ? 11u : 12u;
        column_ = shift(column_, max_col, (keys & HostInputLeft) != 0);
    }
    if (!(keys & HostInputConfirm)) return NameResult::Active;

    if (column_ < 10u || row_ < 3u) {
        const char ch = kGrid[row_][column_];
        if (ch != ' ') {
            if (replace_) draft_.clear();
            draft_.push_back(ch);
            replace_ = false;
        }
        return NameResult::Active;
    }

    if (row_ == 3u) {
        if (!draft_.empty() && draft_.back() != ' ') draft_.push_back(' ');
        replace_ = false;
        return NameResult::Active;
    }
    if (row_ == 4u) {
        if (!draft_.empty()) draft_.resize(previous_character(draft_));
        replace_ = false;
        return NameResult::Active;
    }
    if (row_ == 5u) {
        draft_.clear();
        editing_ = false;
        return new_game_ ? NameResult::Cancelled : NameResult::Active;
    }
    return commit_name();
}

bool NameEntry::update(Session& game, u32 keys) {
    return step(game, keys) == NameResult::Active;
}

void NameEntry::draw(const Session& game, engine::sim::HostBridge& host, [[maybe_unused]] f32 scale) const {
    auto& frame = host.frame;
    frame.active_mode = "NameEntry";
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    if (member_ >= count(game)) return;
    const auto* member = game.world.registry().try_get<MemberName>(actor(game, member_));
    if (!member) return;
    const Str shown_name = editing_ ? draft_ : Str{member->display()};
    frame.status_banner = shown_name;
    draw_menu_backdrop(host, 9);

    const auto aspect = static_cast<f32>(host.width) / static_cast<f32>(std::max<u32>(host.height, 1u));
    const auto c = make_psx_canvas(aspect);
    const auto& art = game_content(host).art;

    // Top default-name banner.
    draw_battle_panel(frame, art, aspect, c.x(34.0f), c.y(18.0f), c.w(252.0f), c.h(16.0f), 10, false);
    const StrView default_name = (new_game_ || member->name == "Whelp") ? StrView{"Ryu"} : StrView{member->name};
    label(frame, c.x(38.0f), c.y(20.0f), c.h(12.0f), "Default name: " + Str{default_name}, Vec4{1.0f});

    // Left member portrait and active name field.
    draw_window(host, c.x(35.0f), c.y(46.0f), c.w(125.0f), c.h(47.0f), true);
    const u32 portrait_id = (new_game_ || member->name == "Whelp") ? 0u : actor_index(member->name, 0u);
    draw_portrait(host, portrait_id, c.x(38.0f), c.y(45.0f), c.h(48.0f), 15);
    label(frame, c.x(91.0f), c.y(56.0f), c.h(10.0f), "NAME", {1.0f, 0.72f, 0.45f, 1.0f});
    label(frame, c.x(91.0f), c.y(68.0f), c.h(12.0f), preview(shown_name), Vec4{1.0f});
    if (editing_) {
        const f32 ul_x = 91.0f + static_cast<f32>(std::min<usize>(shown_name.size(), 6u)) * 8.0f;
        rect(frame, c.x(ul_x), c.y(81.0f), c.w(8.0f), c.h(1.0f), Vec4{1.0f}, 16);
    }

    // Right control legend and child Ryu preview inset.
    draw_window(host, c.x(171.0f), c.y(46.0f), c.w(120.0f), c.h(47.0f), true);
    for (usize row = 0; row < kLegend.size(); ++row) {
        label(frame, c.x(178.0f), c.y(48.5f + static_cast<f32>(row) * 8.4f), c.h(7.0f), kLegend[row], Vec4{1.0f});
    }
    rect(frame, c.x(248.0f), c.y(49.0f), c.w(36.0f), c.h(40.0f), {0.08f, 0.07f, 0.06f, 0.88f}, 12);
    if (frame.sprites.size() > 27u && frame.sprites[27u].height > 0u) {
        draw_sprite(frame, frame.sprites[27u], {c.x(266.0f), c.y(86.0f)}, c.h(34.0f), aspect, false, 15);
    }

    // 7x12 retail character and command grid.
    draw_window(host, c.x(24.0f), c.y(103.0f), c.w(272.0f), c.h(123.0f), true);
    for (usize row = 0; row < kGrid.size(); ++row) {
        const f32 cy = 109.0f + static_cast<f32>(row) * 14.0f;
        for (usize col = 0; col < 12u; ++col) {
            const f32 cx = grid_cell_x(col);
            if (row >= 3u && col == 10u) {
                const Vec4 color = row <= 4u ? Vec4{1.0f, 0.92f, 0.35f, 1.0f} : Vec4{0.92f, 0.42f, 0.36f, 1.0f};
                label(frame, c.x(cx), c.y(cy), c.h(12.0f), kRowCommands[row - 3u], color);
                continue;
            }
            if (row >= 3u && col == 11u) continue;
            if (kGrid[row][col] != ' ') {
                label(frame, c.x(cx), c.y(cy), c.h(12.0f), kGrid[row].substr(col, 1), Vec4{1.0f});
            }
        }
    }
    if (editing_) {
        const f32 cur_x = grid_cell_x(column_);
        const f32 cur_y = 109.0f + static_cast<f32>(row_) * 14.0f;
        draw_cursor(host, c.x(cur_x - 20.0f), c.y(cur_y + 2.0f), c.h(12.0f), 16);
    }
}
} // namespace bof3
