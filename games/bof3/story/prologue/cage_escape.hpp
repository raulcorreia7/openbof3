#pragma once

// [bof3:dauna_mine.cage_escape] Source: SCENA00 (emi/scenario/scena00/00 :: Scene_RunCageEscape)
#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Train cage script. Timers and streaks are shared with the area program, which
// can replace the whole state on load or between two controller samples.
struct CageEscape {
    enum Phase : u8 { Enter = 0, Settle = 3, Prompt = 4, Rock = 5, Shake = 6, AwaitDrop = 7, Fade = 8, Leave = 9 };

    struct Rules {
        static constexpr u32 kDefaultSettleTicks = 60u;
        static constexpr u32 kDefaultTimeoutTicks = 900u;
        static constexpr u32 kDefaultResetAfterTicks = 21u;
        static constexpr u32 kDefaultRequiredPresses = 31u;
        u32 settle{kDefaultSettleTicks}, timeout{kDefaultTimeoutTicks}, reset_after{kDefaultResetAfterTicks},
            presses{kDefaultRequiredPresses};
    } rules;

    static constexpr u32 kSignalStart = 16u;
    static constexpr u32 kSignalPrompt = 17u;
    static constexpr u32 kSignalTilt = 18u;
    static constexpr u32 kSignalShake = 19u;
    static constexpr u32 kSignalAwaitDrop = 21u;
    static constexpr u32 kSignalFade = 23u;
    static constexpr u32 kRattleIntervalFrames = 4u;
    static constexpr u32 kFacingCycleCount = 4u;

    struct State {
        u32 phase{}, timer{}, taps{}, idle{}, signal{};
    } state{};

    struct Input {
        u32 frame{}, facing{};
        bool window_idle{}, up{}, right{}, down{}, left{};
        i32 direction{-1}; // Negative when the room has no script for this combination.
        u32 (*increment)(u32) noexcept = [](u32 value) noexcept { return value + 1; };
    };

    struct Cue {
        enum Kind : u8 { None, Start, Tilt, Rattle, FadeOut, Woods } kind{};
        State during{};
        i32 x{}, y{}, direction{-1};
        bool clear_before{}, clear_after{}, won{};
    };

    [[nodiscard]] Cue Advance(const Input& input) noexcept;

private:
    bool Expired() noexcept;
    Cue Press(const Input& input) noexcept;
};

} // namespace bof3
