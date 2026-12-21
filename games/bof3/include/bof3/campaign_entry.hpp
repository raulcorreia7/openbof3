#pragma once

#include <cstdint>

namespace bof3 {

// Config closes into either the Camp menu or a fresh campaign. The countdown
// advances on menu dispatches, independently of the window effect's duration.
struct CampaignEntry {
    enum class Phase : std::uint8_t { Idle, Sliding, Countdown, Loading, Requested };
    enum class Event : std::uint8_t { CloseCamp, CloseNewGame, Tick, FirstArea };

    struct Rules {
        unsigned slide_ticks{5}, fade_ticks{30};
        unsigned mine_x{99}, mine_y{12};
    } rules;

    Phase phase{};
    unsigned elapsed{}, remaining{};

    void advance(Event event) noexcept {
        switch (event) {
        case Event::CloseCamp:
            if (phase != Phase::Sliding) elapsed = 0;
            phase = ++elapsed >= rules.slide_ticks ? Phase::Idle : Phase::Sliding;
            break;
        case Event::CloseNewGame:
            phase = Phase::Countdown;
            remaining = rules.fade_ticks;
            break;
        case Event::Tick:
            // Launch on the dispatch after the last visible countdown tick.
            if (remaining)
                --remaining;
            else
                phase = Phase::Loading;
            break;
        case Event::FirstArea:
            phase = Phase::Requested;
            break;
        }
    }
};

} // namespace bof3
