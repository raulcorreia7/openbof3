#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <span>
#include <vector>

namespace bof3 {

// Each cell holds a glyph or a command from the active name-entry page.
struct NameEditor {
    using Glyph = std::uint8_t;
    struct Grid {
        std::span<const Glyph> cells;
        std::size_t columns{};
        std::size_t command_width{};
    };

    struct Input {
        bool up{}, down{}, left{}, right{};
        bool choose{}, next{}, back{}, erase{}, start{};
    };

    enum class Cue : std::uint8_t { None, Move, Shift, Pick, Accept, Delete, Blocked };

    // Movement, selection and editing can all produce sounds on one dispatch.
    struct Effects {
        Cue movement{}, selection{}, edit{};
        bool changed{}, quit{}, press_start{}, confirmed{};
    };

    std::vector<Glyph> draft;
    std::size_t row{}, column{}, slot{};

    void reset(std::span<const Glyph> initial) {
        draft.assign(initial.begin(), initial.end());
        row = column = slot = 0;
    }

    [[nodiscard]] Effects advance(const Grid& grid, std::span<const Glyph> fallback, Input input) noexcept {
        Effects effects;
        if (grid.columns == 0 || grid.cells.size() % grid.columns || grid.command_width >= grid.columns ||
            row >= grid.cells.size() / grid.columns || column >= grid.columns || slot >= draft.size() ||
            fallback.size() != draft.size())
            return effects;

        if (input.up || input.down || input.left || input.right) {
            move(grid, input);
            effects.movement = Cue::Move;
        }
        if (input.choose) choose(grid.cells[row * grid.columns + column], effects);

        if (input.next || input.back) {
            if (shift(input.next)) effects.edit = Cue::Shift;
        } else if (input.erase) {
            if (slot && (draft[slot] == blank || draft[slot] == 0)) --slot;
            draft[slot] = blank;
            effects.changed = true;
            effects.edit = Cue::Delete;
        } else if (input.start || effects.press_start) {
            const auto used = std::ranges::find_if(std::views::reverse(draft), [](Glyph g) { return g != blank; });
            if (used == draft.rend()) {
                std::ranges::copy(fallback, draft.begin());
            } else {
                std::fill(used.base(), draft.end(), Glyph{});
            }
            effects.confirmed = true;
            effects.edit = Cue::Accept;
        }
        return effects;
    }

private:
    enum class Key : Glyph { Hole, Next, Back, Quit, Start, Alternate };
    static constexpr Glyph blank = 0xff;

    void move(const Grid& grid, Input input) noexcept {
        const auto cell = [&]() { return static_cast<Key>(grid.cells[row * grid.columns + column]); };
        const bool vertical = input.up || input.down;
        const bool reverse = vertical ? input.up : input.left;
        // A wide command has a direct horizontal exit, even into an empty cell.
        if (!vertical && cell() > Key::Hole && cell() <= Key::Alternate) {
            column = reverse ? grid.columns - grid.command_width - 1 : 0;
            return;
        }
        auto& index = vertical ? row : column;
        const auto extent = vertical ? grid.cells.size() / grid.columns : grid.columns;
        for (std::size_t visited = 0; visited < extent; ++visited) {
            if (reverse)
                index = index ? index - 1 : extent - 1;
            else
                index = (index + 1) % extent;
            if (cell() != Key::Hole) break;
        }
    }

    bool shift(bool forward) noexcept {
        if (forward) {
            if (slot + 1 == draft.size()) return false;
            ++slot;
        } else {
            if (!slot) return false;
            --slot;
        }
        return true;
    }

    void choose(Glyph glyph, Effects& effects) noexcept {
        const auto key = static_cast<Key>(glyph);
        effects.selection = Cue::Pick;
        switch (key) {
        case Key::Next:
        case Key::Back:
            if (!shift(key == Key::Next)) effects.selection = Cue::Blocked;
            break;
        case Key::Quit:
            effects.quit = true;
            break;
        case Key::Start:
            effects.selection = Cue::None;
            effects.press_start = true;
            break;
        default:
            draft[slot] = glyph;
            effects.changed = true;
            shift(true);
            break;
        }
    }
};

} // namespace bof3
