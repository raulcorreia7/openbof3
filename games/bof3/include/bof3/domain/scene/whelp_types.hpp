#pragma once

#include <bof3/types.hpp>

namespace bof3::whelp_scene {

enum class Sequence : u8 { Awakening, Escape, Capture, Breakout, Dock, Railcar };

// Scenario entry points are also save and battle continuation identifiers.
enum Awakening : u8 {
    Start,
    Descend,
    DescendResumed,
    AwaitQuake,
    Tremor,
    AwaitBurst,
    Burst,
    AwaitFlash,
    Flash,
    AwaitStream,
    Reenter,
    FadeIn,
    AwaitMusic,
    AwaitShake,
    Shake,
    AwaitFight,
    InBattle,
    Victory
};

enum class Action : u8 {
    Wait,
    Begin,
    ResetCamera,
    Spawn,
    WhiteOut,
    HideArea,
    Stream,
    EnterMine,
    PlayMusic,
    GaryAndMogu,
    FreeParty,
    MeetEngineer,
    MeetForeman,
    MeetMiners,
    FightEngineer,
    FightForeman,
    FightMiners,
    Resume,
    Leave,
    OpenRoute,
    WorkerAndOperator,
    CaptureMessage,
    FocusCage,
    Hoist,
    Pan,
    RestoreMusic,
    EnterDock,
    Breakout,
    LeaveDock,
    Approach,
    Board
};

struct Input {
    u32 request{};
    u32 room_step{};
    bool blocked{}, idle{}, ready{};
    i32 quake{};
    u32 roll{};
};

struct Effects {
    Action action{};
    u32 signal{};
    i32 height{}, focus{}, shake{};
    i32 request_delta{};
    bool rattle{};
};

// A native script may change only one field between ticks. Compare its
// input with the last exported values, independently of live world edits.
struct Published {
    u32 phase{}, remaining{}, strength{};
    bool active{};
};

struct State {
    Sequence sequence{};
    u32 phase{}, remaining{};
    // This is the script's shared byte, which can also be changed by area programs.
    u8 strength{};
};

[[nodiscard]] constexpr bool tick_remaining(u32& remaining) noexcept {
    if (!remaining) return true;
    --remaining;
    return false;
}

} // namespace bof3::whelp_scene
