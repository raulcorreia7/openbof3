#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Block actor collision, destination path probing and push responses.
// All behavior is explicit-argument and owned per world; no mutable globals.
struct BlockMotion {
    enum class Response : u8 { Slide, Shatter };
    enum class FlagAction : u8 { None, Set, Clear };

    struct PathProbe {
        i32 x{}, y{};
        i32 (*find)(i32 x, i32 y, i32 reach){};
        void (*signal)(u32 slot){};
        i32 (*solid)(i32 cell_x, i32 cell_y){};
        i32 (*height)(i32 x, i32 y){};
    };

    struct CellEffects {
        void (*height_set)(i32 x, i32 y, u32 value){};
        u32 (*cell_get)(i32 x, i32 y){};
        void (*cell_set)(i32 x, i32 y, u32 code){};
    };

    struct Push {
        u32 direction{};
        i32 vx{}, vy{};
        u32 timer{};
        i32 move_x{}, move_y{};
    };

    struct Slide {
        i32 x{}, y{};
        u32 timer{};
        bool finished{};
        FlagAction flag{FlagAction::None};
    };

    struct Shatter {
        u32 timer{};
        bool clear{};
    };

    struct Start {
        u32 direction{};
        i32 tint_r{}, tint_g{}, tint_b{};
        u32 voice_flags{};
        u32 scratch_row{};
        u32 param{};
        u32 mode{};
    };

    static constexpr u32 kFacingUp = 1;
    static constexpr i32 kTintDelta = -0x80;
    static constexpr u32 kVoiceFlags = 1;
    static constexpr u32 kPushTicks = 16;
    static constexpr i32 kPushSpeed = 2;
    static constexpr u32 kBlockHeight = 0x10;
    static constexpr u32 kBlockCode = 0x11;
    static constexpr u32 kByteMask = 0xFFu;
    static constexpr u32 kCellTypeMask = 0xF0u;
    static constexpr u32 kCellCodeThreshold = 0xC0u;
    static constexpr u32 kCellCodeHazard = 0x80u;
    static constexpr u32 kCellCodeAltBlocked = 0xA0u;
    static constexpr u32 kCellCodeSplit = 0x20u;
    static constexpr u32 kWholeFixedMask = 0xFFFF0000u;
    static constexpr u32 kFixedOne = 0x10000u;
    static constexpr u32 kFixedShift = 16u;
    static constexpr u32 kShiftRightCell = 8u;
    static constexpr u32 kShiftBelowCell = 16u;
    static constexpr u32 kShiftDiagCell = 24u;
    static constexpr i32 kAngelX = (17 << 16) + 0x8000;
    static constexpr i32 kAngelY = (74 << 16) + 0x8000;

    static bool DefaultSolid(u32 code) noexcept;
    static Response DefaultPushResponse(bool blocked) noexcept;
    static Push DefaultPush(u32 facing, i32 offset_x, i32 offset_y, i32 pos_x, i32 pos_y) noexcept;
    static Slide DefaultSlide(i32 x, i32 y, i32 vx, i32 vy, u32 timer, bool angel_area) noexcept;
    static Shatter DefaultShatter(u32 timer) noexcept;
    static Start DefaultStart(u32 mode, u32 param) noexcept;
    static bool DefaultBlocked(PathProbe probe) noexcept;
    static u32 DefaultClaim(i32 fixed_x, i32 fixed_y, CellEffects fx) noexcept;
    static void DefaultRelease(i32 fixed_x, i32 fixed_y, u32 saved, CellEffects fx) noexcept;

    bool (*solid)(u32 cell_code) noexcept = &DefaultSolid;
    Response (*push_response)(bool blocked) noexcept = &DefaultPushResponse;
    Push (*push)(u32 facing, i32 offset_x, i32 offset_y, i32 pos_x, i32 pos_y) noexcept = &DefaultPush;
    Slide (*slide)(i32 x, i32 y, i32 vx, i32 vy, u32 timer, bool angel_area) noexcept = &DefaultSlide;
    Shatter (*shatter)(u32 timer) noexcept = &DefaultShatter;
    Start (*start)(u32 mode, u32 param) noexcept = &DefaultStart;
    bool (*blocked)(PathProbe) noexcept = &DefaultBlocked;
    u32 (*claim)(i32, i32, CellEffects) noexcept = &DefaultClaim;
    void (*release)(i32, i32, u32, CellEffects) noexcept = &DefaultRelease;

    [[nodiscard]] bool Valid() const noexcept {
        return solid && push_response && push && slide && shatter && start && blocked && claim && release;
    }
};

} // namespace bof3
