#pragma once

#include <algorithm>
#include <cstdint>

namespace bof3 {

// START title menu, from completion of the last card read through the fade.
struct TitleChoice {
    enum class Card : std::uint8_t { Saved, Free, Missing, Full };
    enum class Notice : std::uint8_t { None, NoCard, NoSpace };
    enum class Phase : std::uint8_t { Setup, Slide, Pick, Fade };
    enum class Destination : std::uint8_t { Wait, NewGame, Continue };

    struct Input {
        bool enabled;
        bool vertical_pressed;
        bool accept_pressed;
        bool window_idle;
    };
    struct Step {
        bool moved{};
        bool confirmed{};
        Destination destination{};
    };

    bool has_save{};
    bool new_game{};
    unsigned top{}, bottom{}, slide_ticks{};
    Phase phase{};

    [[nodiscard]] Notice begin(Card a, Card b) noexcept {
        *this = {};
        has_save = a == Card::Saved || b == Card::Saved;
        new_game = !has_save;
        if (has_save || a == Card::Free || b == Card::Free) return Notice::None;
        if (a == Card::Missing && b == Card::Missing) return Notice::NoCard;
        return Notice::NoSpace;
    }

    // Draw the current state before advancing. Input edges are not buffered across the slide.
    [[nodiscard]] Step advance(Input input) noexcept {
        switch (phase) {
        case Phase::Setup:
            phase = Phase::Slide;
            break;
        case Phase::Slide:
            ++slide_ticks;
            top = std::min(top + 8, new_game ? 128u : 64u);
            bottom = std::min(bottom + 8, new_game ? 64u : 128u);
            if (slide_ticks == 16) phase = Phase::Pick;
            break;
        case Phase::Pick: {
            if (!input.enabled) break;
            const bool moved = has_save && input.vertical_pressed;
            if (moved) new_game = !new_game;
            top = new_game ? std::min(top + 8, 128u) : std::max(top - 8, 64u);
            bottom = new_game ? std::max(bottom - 8, 64u) : std::min(bottom + 8, 128u);
            if (input.accept_pressed) phase = Phase::Fade;
            return {moved, input.accept_pressed};
        }
        case Phase::Fade:
            if (input.window_idle) return {.destination = new_game ? Destination::NewGame : Destination::Continue};
            break;
        }
        return {};
    }
};

} // namespace bof3
