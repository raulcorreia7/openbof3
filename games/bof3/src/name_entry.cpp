#include "name_entry.hpp"

#include "session.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3 {
namespace {
constexpr auto letters = std::to_array<StrView>(
    {"ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ.!?-", "abcdefghij", "klmnopqrst", "uvwxyz()/,", "0123456789"});
enum class Key : u8 { Space, Erase, Clear, Reset, Done };
constexpr auto actions = std::to_array<StrView>({"Space", "Erase", "Clear", "Reset", "Done"});
constexpr usize rows = letters.size() + 1;
constexpr Vec4 gold{1.0f, .84f, .52f, 1.0f};
constexpr Vec4 green{.58f, .92f, .78f, 1.0f};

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

void NameEntry::open(const Session&) {
    *this = {};
}

bool NameEntry::update(Session& game, u32 keys) {
    using namespace engine::sim;
    const auto size = count(game);
    if (member_ >= size) return false;
    if (keys & HostInputCancel) {
        if (!editing_) return false;
        editing_ = false;
        draft_.clear();
        return true;
    }
    if (!editing_ && (keys & (HostInputLeft | HostInputRight | HostInputUp | HostInputDown))) {
        member_ = shift(member_, size, (keys & (HostInputLeft | HostInputUp)) != 0);
        return true;
    }
    auto* member = game.world.registry().try_get<MemberName>(actor(game, member_));
    if (!member) return false;
    if (!editing_) {
        if (keys & HostInputConfirm) {
            editing_ = true;
            replace_ = true;
            draft_ = member->display();
            row_ = column_ = 0;
        }
        return true;
    }

    if (keys & (HostInputUp | HostInputDown)) {
        if (row_ == letters.size()) column_ *= 2;
        row_ = shift(row_, rows, (keys & HostInputUp) != 0);
        if (row_ == letters.size()) column_ /= 2;
    }
    const bool command = row_ == letters.size();
    if (keys & (HostInputLeft | HostInputRight))
        column_ = shift(column_, command ? actions.size() : letters[row_].size(), (keys & HostInputLeft) != 0);
    if (!(keys & HostInputConfirm)) return true;

    if (!command) {
        if (replace_) draft_.clear();
        draft_.push_back(letters[row_][column_]);
    } else {
        switch (static_cast<Key>(column_)) {
        case Key::Space:
            if (!draft_.empty() && draft_.back() != ' ') draft_.push_back(' ');
            break;
        case Key::Erase:
            if (!draft_.empty()) draft_.resize(previous_character(draft_));
            break;
        case Key::Clear:
            draft_.clear();
            break;
        case Key::Reset:
            draft_ = member->name;
            break;
        case Key::Done:
            if (!draft_.empty() && draft_.back() == ' ') draft_.pop_back();
            if (draft_.empty()) return true;
            member->alias = draft_ == member->name ? Str{} : draft_;
            editing_ = false;
            break;
        }
    }
    replace_ = false;
    return true;
}

void NameEntry::draw(const Session& game, engine::sim::HostBridge& host, f32 scale) const {
    auto& frame = host.frame;
    frame.active_mode = "NameEntry";
    if (member_ >= count(game)) return;
    const auto* member = game.world.registry().try_get<MemberName>(actor(game, member_));
    if (!member) return;
    const auto aspect = static_cast<f32>(host.width) / static_cast<f32>(host.height);
    const f32 width = std::min(.94f, 1.26f / aspect);
    const f32 x = (1.f - width) / 2;
    const f32 left = x + width * .06f;
    const f32 grid = width * .88f;
    const f32 cell = grid / 10;
    const f32 text = .04f * scale;
    const auto& name = editing_ ? draft_ : member->display();
    frame.status_banner = name;
    draw_window(host, x, .065f, width, .215f);
    draw_portrait(host, actor_index(member->name, member->name == "Whelp" ? 0u : 7u), left, .096f, .15f * scale);
    const f32 start = left + .18f * width;
    label(frame, start, .105f, .031f * scale, std::format("Name Entry   /   {} of {}", member_ + 1, count(game)),
          green);
    if (editing_ && replace_) rect(frame, start - .006f, .158f, width * .63f, .066f, {.14f, .29f, .42f, 1}, 13);
    label(frame, start, .17f, text, preview(name), gold);
    if (editing_ && name.empty()) label(frame, start, .17f, text, "Enter a name", green);
    draw_window(host, x, .293f, width, .64f);
    for (usize row = 0; row < rows; ++row) {
        const bool command = row == letters.size();
        const f32 step = command ? cell * 2 : cell;
        const f32 y = .34f + static_cast<f32>(row) * .063f;
        const usize columns = command ? actions.size() : letters[row].size();
        for (usize col = 0; col < columns; ++col) {
            const f32 p = left + step * static_cast<f32>(col);
            const bool focus = editing_ && row == row_ && col == column_;
            if (focus) {
                rect(frame, p, y - .007f, step, .053f, {.16f, .31f, .43f, 1}, 13);
                draw_cursor(host, p - .008f, y, .032f * scale);
            }
            const auto key = command ? actions[col] : letters[row].substr(col, 1);
            const Vec4 color = command ? green : Vec4{1};
            label(frame, p + step * (command ? .18f : .36f), y, command ? text * .75f : text, key,
                  focus ? gold : color);
        }
    }
    const StrView help =
        editing_ ? "Enter   Select     Done   Save     Esc   Cancel" : "← →   Member     Enter   Edit     Esc   Back";
    label(frame, left, .863f, .029f * scale, help, green);
}
} // namespace bof3
