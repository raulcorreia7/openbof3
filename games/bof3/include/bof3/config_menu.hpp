#pragma once

#include <bof3/types.hpp>

#include <bit>
#include <span>

namespace bof3 {

// Shared by New Game and Camp. The current row is drawn before the menu consumes input.
struct ConfigMenu {
    enum class Phase : u8 { Header, Options, Bindings, Close };
    enum class Row : u8 { Accept, Defaults, Speed, Style, Color, Sound, AutoRun, Bindings, FirstButton };
    enum class Cue : u8 { None, Move, Change, Slide, Assign, Reset, Back };

    struct Settings {
        u32 speed{}, style{}, color{};
        bool mono{}, auto_run{};
    };

    struct Input {
        bool editing{};
        bool up{}, down{}, left{}, right{};
        bool accept{}, cancel{}, start{};
        u16 assignment{};
        std::span<const u16> bindings{};
    };

    struct Step {
        Cue first{}, second{}, third{};
        bool reset{};
        u16 binding{};
        usize swap{};
    };

    Phase phase{};
    u32 row{}, timer{};
    bool new_game{};
    Settings settings{};
    u32 speeds{}, styles{}, colors{}, button_count{};

    // Options and assignments run before the direction-repeat query. Entering the
    // binding list skips that query, preserving the existing input repeat clock.
    [[nodiscard]] Step advance(const Input& input) noexcept {
        switch (phase) {
        case Phase::Header:
            return header(input);
        case Phase::Options:
            return input.editing ? edit(input) : navigate(input);
        case Phase::Bindings:
            return input.editing ? assign(input) : move_binding(input);
        case Phase::Close:
            return {};
        }
        return {};
    }

private:
    static constexpr u32 first_button = static_cast<u32>(Row::FirstButton);

    Step header(const Input& input) noexcept {
        timer = 0;
        Step result;
        if (input.left || input.right) {
            row = row ? 0u : 1u;
            result.first = Cue::Change;
        }
        if (input.up || input.down) {
            result.second = Cue::Move;
            row = static_cast<u32>(input.up ? Row::Bindings : Row::Speed);
            phase = Phase::Options;
        } else if (input.accept && row) {
            settings = {.speed = 1};
            result.second = Cue::Reset;
            result.reset = true;
        } else if (input.accept || (new_game ? input.start : input.cancel)) {
            phase = Phase::Close;
            if (!new_game) {
                result.second = Cue::Back;
                result.third = Cue::Slide;
            }
        }
        return result;
    }

    static u32 cycle(u32 value, u32 count, bool forward) noexcept {
        if (!count) return value;
        if (forward) return value + 1 >= count ? 0 : value + 1;
        return value ? value - 1 : count - 1;
    }

    Step edit(const Input& input) noexcept {
        const auto option = static_cast<Row>(row);
        const bool open_bindings = option == Row::Bindings && input.accept;
        if (!input.left && !input.right && !open_bindings) return {};
        switch (option) {
        case Row::Speed:
            settings.speed = cycle(settings.speed, speeds, input.right);
            break;
        case Row::Style:
            settings.style = cycle(settings.style, styles, input.right);
            break;
        case Row::Color:
            settings.color = cycle(settings.color, colors, !input.left);
            break;
        case Row::Sound:
            settings.mono = !settings.mono;
            break;
        case Row::AutoRun:
            settings.auto_run = !settings.auto_run;
            break;
        case Row::Bindings:
            phase = Phase::Bindings;
            row = first_button;
            break;
        default:
            return {};
        }
        return {Cue::Change};
    }

    Step navigate(const Input& input) noexcept {
        Step result;
        if (input.up || input.down) {
            result.first = Cue::Move;
            timer = 0;
            if (input.up)
                --row;
            else
                ++row;
            if (row < static_cast<u32>(Row::Speed) || row >= first_button) {
                row = 0;
                phase = Phase::Header;
            }
        } else if (input.cancel || input.start) {
            result.first = Cue::Back;
            row = 0;
            phase = Phase::Header;
        }
        if (timer < 3) ++timer;
        return result;
    }

    static Step assign(const Input& input) noexcept {
        if (!input.assignment) return {};
        const auto bit = static_cast<u16>(1u << std::countr_zero(input.assignment));
        usize index = 0;
        while (index < input.bindings.size() && !(input.bindings[index] & bit)) ++index;
        return {.first = Cue::Assign, .binding = bit, .swap = index};
    }

    Step move_binding(const Input& input) noexcept {
        if (input.up || input.down) {
            const auto next = cycle(row - first_button, button_count, !input.up);
            const bool wrapped = input.up ? row == first_button : next == 0;
            row = first_button + next;
            return {Cue::Move, wrapped ? Cue::Move : Cue::None};
        }
        if (input.left || input.right) {
            row = static_cast<u32>(Row::Bindings);
            phase = Phase::Options;
            return {Cue::Change};
        }
        if (input.start) {
            row = 0;
            phase = Phase::Header;
            return {Cue::Back};
        }
        return {};
    }
};

} // namespace bof3
