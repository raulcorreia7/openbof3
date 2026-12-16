#pragma once

#include <bof3/title_choice.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3 {

// Each character has a roll count and an equally sized row of temporary bonuses.
struct StartingRoster {
    std::span<const std::uint8_t> rolls_per_bonus;
    std::span<std::uint8_t> bonuses;
    unsigned row_size{};
};

// The rolled bonuses are discarded, but every draw advances the same stream used by encounters.
// Rebuild each character immediately so stat hooks observe the correct stream and subsequent rows.
[[nodiscard]] inline TitleChoice::Destination leave_start_menu(const TitleChoice& choice, bool window_idle,
                                                               StartingRoster roster, auto draw, auto rebuild) {
    if (!window_idle) return TitleChoice::Destination::Wait;
    unsigned member = 0;
    for (const auto rolls : roster.rolls_per_bonus) {
        const auto row = roster.bonuses.first(roster.row_size);
        for (std::size_t n = 0; n < rolls * row.size(); ++n) (void)draw();
        std::ranges::fill(row, 0);
        rebuild(member++);
        roster.bonuses = roster.bonuses.subspan(row.size());
    }
    return choice.new_game ? TitleChoice::Destination::NewGame : TitleChoice::Destination::Continue;
}

} // namespace bof3
