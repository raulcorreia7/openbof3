#pragma once

#include <cstdint>

namespace bof3 {

// Area programs also write these values on arrival, after saves and while a
// scene is waiting. The caller supplies the currently visible script state.
struct CedarScene {
    enum class Stage : std::uint8_t { EnterWoods, EnterCabin, EnterMap, Arrival, Waking };
    struct State {
        unsigned phase{}, request{}, route{}, signal{};
    } state;
    struct Position {
        int x{}, y{};
    };
    struct Rules {
        Position tree{71, 29}, cabin{43, 32}, bedside{82, 35}, doorway{79, 5}, dream{96, 18}, morning{95, 49};
    } rules;
    struct Input {
        Stage stage{};
        bool complete{}, idle{}, moving{};
    };
    struct Cue {
        enum Kind : std::uint8_t {
            None,
            Begin,
            ShowCabin,
            Revisit,
            Beam,
            Reveal,
            WorldMap,
            Tree,
            Pan,
            Home,
            Bedside,
            Doorway,
            Dream,
            Flash,
            Fade,
            Morning,
            Outside,
            Control
        } kind{};
        Position target{};
    };

    [[nodiscard]] Cue advance(Input input) noexcept {
        switch (input.stage) {
        case Stage::EnterWoods:
            if (input.complete || state.signal) return {};
            state.phase = 0;
            return {Cue::Begin};
        case Stage::EnterCabin:
            switch (state.signal) {
            case 0:
                return {input.complete ? Cue::None : Cue::ShowCabin};
            case 3:
            case 4:
                return {Cue::Revisit};
            case 7:
                return {input.complete ? Cue::None : Cue::Beam};
            case 8:
                return {Cue::Reveal};
            default:
                return {};
            }
        case Stage::EnterMap:
            state = {};
            return {Cue::WorldMap};
        case Stage::Arrival:
            return arrive();
        case Stage::Waking:
            return wake(input);
        }
        return {};
    }

private:
    Cue arrive() noexcept {
        if (state.phase == 0 && state.request == 1) {
            state = {1, state.request, 1, 1};
            return {Cue::Tree, rules.tree};
        }
        if (state.phase == 1) {
            state.phase = 2;
            return {Cue::Pan};
        }
        if (state.phase == 2 && state.request == 30) {
            state = {};
            return {Cue::Home, rules.cabin};
        }
        return {};
    }

    Cue wake(Input input) noexcept {
        // Room programs signal each camera cut through the request byte.
        struct Cut {
            unsigned phase, request, route;
            Cue::Kind cue;
            Position target;
        };
        const Cut cuts[]{
            {0, 2, 1, Cue::Bedside, rules.bedside},  {1, 4, 2, Cue::Doorway, rules.doorway},
            {2, 10, 3, Cue::Dream, rules.dream},     {9, 3, 4, Cue::Morning, rules.morning},
            {10, 1, 5, Cue::Outside, rules.doorway},
        };
        for (const auto& cut : cuts) {
            if (state.phase != cut.phase || state.request != cut.request) continue;
            state.route = cut.route;
            if (cut.cue == Cue::Dream) state.signal = 7;
            if (cut.cue == Cue::Morning) state.signal = 0;
            ++state.phase;
            return {cut.cue, cut.target};
        }
        if (state.phase == 3 && state.request == 1) {
            state.phase = 4;
            return {Cue::Flash};
        }
        if (state.phase == 4 && input.idle) {
            state.phase = 8;
            return {Cue::Fade};
        }
        if (state.phase == 8 && input.idle) {
            state.request = 2;
            state.phase = 9;
        } else if (state.phase == 11 && state.request == 1 && !input.moving) {
            state = {};
            return {Cue::Control};
        }
        return {};
    }
};

} // namespace bof3
