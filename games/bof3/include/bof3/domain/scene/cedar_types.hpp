#pragma once

#include <bof3/types.hpp>

namespace bof3::cedar_scene {

enum class Stage : u8 {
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
    u32 phase{}, request{}, route{}, signal{};
};

struct Position {
    i32 x{}, y{};
};

struct Lineup {
    enum class Ryu : u8 { Pajamas, Young } leader{};
    bool release_whelp{}, teepo{}, rei{};
};

struct Angle {
    i32 pitch{}, roll{};
};

struct Rules {
    Lineup opening{Lineup::Ryu::Pajamas, true, false, false};
    Lineup farm{Lineup::Ryu::Young, false, true, true};
    Position tree{71, 29}, cabin{43, 32}, bedside{82, 35}, doorway{79, 5}, dream{96, 18}, morning{95, 49};
    Position outlook{33, 0}, road{22, 0}, hut{84, 29};
    Angle first{-462, 622}, middle{-682, 512}, close{-858, 512};
    u32 pan_ticks{80};
    i32 lift{32}, height{2560}, speed{32}, plates{1};
};

struct Input {
    Stage stage{};
    bool complete{}, idle{}, moving{}, invited{};
    u32 next_tick{};
    bool pressed{}, actor_busy{}, rei_leads{}, message{};
};

struct Cue {
    enum Kind : u8 {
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
    i32 offset{};
    u32 tick{};
    i32 speed{};
    Angle angle{};
    i32 plates{};
};

} // namespace bof3::cedar_scene
