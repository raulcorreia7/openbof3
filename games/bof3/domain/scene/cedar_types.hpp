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

inline constexpr Position kDefaultTreePos{71, 29};
inline constexpr Position kDefaultCabinPos{43, 32};
inline constexpr Position kDefaultBedsidePos{82, 35};
inline constexpr Position kDefaultDoorwayPos{79, 5};
inline constexpr Position kDefaultDreamPos{96, 18};
inline constexpr Position kDefaultMorningPos{95, 49};
inline constexpr Position kDefaultOutlookPos{33, 0};
inline constexpr Position kDefaultRoadPos{22, 0};
inline constexpr Position kDefaultHutPos{84, 29};
inline constexpr Angle kDefaultFirstAngle{-462, 622};
inline constexpr Angle kDefaultMiddleAngle{-682, 512};
inline constexpr Angle kDefaultCloseAngle{-858, 512};
inline constexpr u32 kDefaultPanTicks{80};
inline constexpr i32 kDefaultLift{32};
inline constexpr i32 kDefaultHeight{2560};
inline constexpr i32 kDefaultSpeed{32};

struct Rules {
    Lineup opening{Lineup::Ryu::Pajamas, true, false, false};
    Lineup farm{Lineup::Ryu::Young, false, true, true};
    Position tree = kDefaultTreePos;
    Position cabin = kDefaultCabinPos;
    Position bedside = kDefaultBedsidePos;
    Position doorway = kDefaultDoorwayPos;
    Position dream = kDefaultDreamPos;
    Position morning = kDefaultMorningPos;
    Position outlook = kDefaultOutlookPos;
    Position road = kDefaultRoadPos;
    Position hut = kDefaultHutPos;
    Angle first = kDefaultFirstAngle;
    Angle middle = kDefaultMiddleAngle;
    Angle close = kDefaultCloseAngle;
    u32 pan_ticks = kDefaultPanTicks;
    i32 lift = kDefaultLift;
    i32 height = kDefaultHeight;
    i32 speed = kDefaultSpeed;
    i32 plates{1};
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
