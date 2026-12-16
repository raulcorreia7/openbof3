#pragma once

#include <cstdint>

namespace bof3 {

// Area programs also write these values on arrival, after saves and while a
// scene is waiting. The caller supplies the currently visible script state.
struct CedarScene {
    enum class Stage : std::uint8_t {
        EnterWoods,
        EnterCabin,
        EnterMap,
        Arrival,
        Waking,
        EnterMcNeil,
        EnterFarm,
        OpeningParty,
        FarmParty,
        Ambush,
        AmbushInput,
        AmbushSpawned,
        Plate
    };
    struct State {
        unsigned phase{}, request{}, route{}, signal{};
    } state;
    struct Position {
        int x{}, y{};
    };
    struct Lineup {
        enum class Ryu : std::uint8_t { Pajamas, Young } leader{};
        bool release_whelp{}, teepo{}, rei{};
    };
    struct Angle {
        int pitch{}, roll{};
    };
    struct Rules {
        Lineup opening{Lineup::Ryu::Pajamas, true, false, false};
        Lineup farm{Lineup::Ryu::Young, false, true, true};
        Position tree{71, 29}, cabin{43, 32}, bedside{82, 35}, doorway{79, 5}, dream{96, 18}, morning{95, 49};
        Position outlook{33, 0}, road{22, 0}, hut{84, 29};
        Angle first{-462, 622}, middle{-682, 512}, close{-858, 512};
        unsigned pan_ticks{80};
        int lift{32}, height{2560}, speed{32}, plates{1};
    } rules;
    struct Input {
        Stage stage{};
        bool complete{}, idle{}, moving{}, invited{};
        unsigned next_tick{};
        bool pressed{}, actor_busy{}, rei_leads{}, message{};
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
            Control,
            Visit,
            ClearFarm,
            Recruit,
            Assemble,
            AmbushStart,
            Lift,
            Settle,
            Prompt,
            Signal,
            AmbushReady,
            RoadParty,
            Track,
            FirstShot,
            Theme,
            Shot,
            LastShot,
            Lock,
            AmbushEnd,
            Locked,
            PickLock,
            Return,
            Unlock,
            EnterHut,
            Inside,
            Award
        } kind{};
        Position target{};
        Lineup lineup{};
        int offset{};
        unsigned tick{};
        int speed{};
        Angle angle{};
        int plates{};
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
        case Stage::EnterMcNeil:
            if (input.complete) return {};
            state.request = state.phase = 0;
            return {Cue::Visit};
        case Stage::EnterFarm:
            if (state.signal != 0) return {};
            if (!input.invited) {
                state = {};
                return {Cue::ClearFarm};
            }
            if (input.complete) return {};
            // The camera descent continues at the previous sub-step.
            state.request = state.route = 0;
            return {Cue::Recruit};
        case Stage::OpeningParty:
            return {.kind = Cue::Assemble, .lineup = rules.opening};
        case Stage::FarmParty:
            return {.kind = Cue::Assemble, .lineup = rules.farm};
        case Stage::Plate:
            return plate(input);
        case Stage::Ambush:
            return ambush(input);
        case Stage::AmbushInput:
            if (!input.pressed) return {};
            state.request = 41;
            state.phase = 4;
            return {Cue::Signal};
        case Stage::AmbushSpawned:
            ++state.phase;
            return {Cue::None};
        case Stage::Arrival:
            return arrive();
        case Stage::Waking:
            return wake(input);
        }
        return {};
    }

private:
    Cue ambush(Input input) noexcept {
        switch (state.phase) {
        case 0:
            state.phase = 1;
            return {Cue::AmbushStart};
        case 1:
        case 2: {
            const bool rising = state.phase == 1;
            if (!rising && state.request != 31) return {};
            if (input.next_tick < rules.pan_ticks)
                return {.kind = Cue::Lift, .offset = rising ? rules.lift : -rules.lift, .tick = input.next_tick};
            ++state.phase;
            return {.kind = Cue::Settle, .offset = rising ? rules.height : 0};
        }
        case 3:
            return {state.request == 40 ? Cue::Prompt : Cue::None};
        case 4:
            if (state.request == 42 && !input.moving) {
                state.phase = 0;
                return {Cue::AmbushReady};
            }
            break;
        case 10:
            state.phase = 11;
            return {Cue::RoadParty};
        case 11:
            if (state.request == 1) {
                state.phase = 12;
                return {.kind = Cue::Track, .target = rules.outlook, .speed = rules.speed};
            }
            break;
        case 12:
        case 14:
            if (!input.moving) {
                const bool first = state.phase == 12;
                state.phase = first ? 13 : 17;
                state.request = first ? 2 : 4;
                return {Cue::Signal};
            }
            break;
        case 13:
            if (state.request == 3)
                return {.kind = Cue::FirstShot, .target = rules.road, .speed = rules.speed, .angle = rules.first};
            break;
        case 17:
            if (state.request == 10) {
                state.phase = 18;
                return {Cue::Theme};
            }
            break;
        case 18:
            if (state.request == 11) return {.kind = Cue::Shot, .angle = rules.middle};
            break;
        case 19:
            if (state.request == 16) return {.kind = Cue::Shot, .angle = rules.close};
            break;
        case 20:
            if (state.request == 24) return {.kind = Cue::LastShot, .angle = rules.middle};
            break;
        case 21:
            if (!input.actor_busy) {
                state.phase = 22;
                state.request = 25;
                return {Cue::Lock};
            }
            break;
        case 22:
            if (state.request == 34) {
                state = {.request = state.request};
                return {Cue::AmbushEnd};
            }
            break;
        default:
            break;
        }
        return {};
    }

    Cue plate(Input input) noexcept {
        switch (state.phase) {
        case 0:
            state.phase = input.rei_leads ? 2 : 1;
            return {input.rei_leads ? Cue::PickLock : Cue::Locked};
        case 1:
            if (!input.message) {
                state = {};
                return {Cue::Return};
            }
            break;
        case 2:
            if (!input.message) {
                state.phase = 10;
                return {Cue::Unlock};
            }
            break;
        case 10:
            state.phase = 11;
            return {Cue::EnterHut, rules.hut};
        case 11:
            state.request = 2;
            state.phase = 12;
            return {Cue::Inside};
        case 12:
            if (state.request == 22) {
                state = {0, state.request, 1, 2};
                return {.kind = Cue::Award, .plates = rules.plates};
            }
            break;
        default:
            break;
        }
        return {};
    }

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
