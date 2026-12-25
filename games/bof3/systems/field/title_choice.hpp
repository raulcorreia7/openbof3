#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>

namespace bof3 {

// START title menu, from completion of the last card read through the fade.
struct TitleChoice {
    enum class Card : u8 { Saved, Free, Missing, Full };
    enum class Notice : u8 { None, NoCard, NoSpace };
    enum class Phase : u8 { Setup, Slide, Pick, Fade };
    enum class Destination : u8 { Wait, NewGame, Continue };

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
    u32 top{}, bottom{}, slide_ticks{};
    Phase phase{};

    [[nodiscard]] Notice begin(Card a, Card b) noexcept {
        *this = {};
        has_save = a == Card::Saved || b == Card::Saved;
        new_game = !has_save;
        if (has_save || a == Card::Free || b == Card::Free) return Notice::None;
        if (a == Card::Missing && b == Card::Missing) return Notice::NoCard;
        return Notice::NoSpace;
    }

    static constexpr u32 kSlideStep = 8u;
    static constexpr u32 kMinHeight = 64u;
    static constexpr u32 kMaxHeight = 128u;
    static constexpr u32 kSlideDurationTicks = 16u;

    void AdvanceSlide() noexcept {
        ++slide_ticks;
        top = std::min(top + kSlideStep, new_game ? kMaxHeight : kMinHeight);
        bottom = std::min(bottom + kSlideStep, new_game ? kMinHeight : kMaxHeight);
        if (slide_ticks == kSlideDurationTicks) phase = Phase::Pick;
    }

    [[nodiscard]] Step AdvancePick(Input input) noexcept {
        if (!input.enabled) return {};
        const bool moved = has_save && input.vertical_pressed;
        if (moved) new_game = !new_game;
        top = new_game ? std::min(top + kSlideStep, kMaxHeight) : std::max(top - kSlideStep, kMinHeight);
        bottom = new_game ? std::max(bottom - kSlideStep, kMinHeight) : std::min(bottom + kSlideStep, kMaxHeight);
        if (input.accept_pressed) phase = Phase::Fade;
        return {moved, input.accept_pressed};
    }

    // Draw the current state before advancing. Input edges are not buffered across the slide.
    [[nodiscard]] Step Advance(Input input) noexcept {
        switch (phase) {
        case Phase::Setup:
            phase = Phase::Slide;
            break;
        case Phase::Slide:
            AdvanceSlide();
            break;
        case Phase::Pick:
            return AdvancePick(input);
        case Phase::Fade:
            if (input.window_idle) return {.destination = new_game ? Destination::NewGame : Destination::Continue};
            break;
        }
        return {};
    }
};

} // namespace bof3
