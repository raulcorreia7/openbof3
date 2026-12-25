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

    bool (*solid)(u32 cell_code) noexcept = [](u32 code) noexcept {
        const u32 low = code & kByteMask;
        const u32 high = code & kCellTypeMask;
        return low != 0u && low != kCellCodeThreshold && high != kCellCodeHazard && high != kCellCodeAltBlocked &&
               low != kCellCodeSplit;
    };

    Response (*push_response)(bool blocked) noexcept = [](bool blocked) noexcept {
        return blocked ? Response::Shatter : Response::Slide;
    };

    Push (*push)(u32 facing, i32 offset_x, i32 offset_y, i32 pos_x,
                 i32 pos_y) noexcept = [](u32 facing, i32 offset_x, i32 offset_y, i32 pos_x, i32 pos_y) noexcept {
        const i32 vx = offset_x * kPushSpeed;
        const i32 vy = offset_y * kPushSpeed;
        const auto step = static_cast<i32>(kPushTicks);
        return Push{facing, vx, vy, kPushTicks, pos_x + vx * step, pos_y + vy * step};
    };

    Slide (*slide)(i32 x, i32 y, i32 vx, i32 vy, u32 timer,
                   bool angel_area) noexcept = [](i32 x, i32 y, i32 vx, i32 vy, u32 timer, bool angel_area) noexcept {
        const u32 next = static_cast<u8>(timer - 1u);
        const auto moved_x = x + vx;
        const auto moved_y = y + vy;
        Slide result{moved_x, moved_y, next, next == 0u, FlagAction::None};
        if (result.finished && angel_area) {
            result.flag = moved_x == kAngelX && moved_y == kAngelY ? FlagAction::Set : FlagAction::Clear;
        }
        return result;
    };

    Shatter (*shatter)(u32 timer) noexcept = [](u32 timer) noexcept {
        const u32 next = static_cast<u8>(timer - 1u);
        return Shatter{next, next == 0u};
    };

    Start (*start)(u32 mode, u32 param) noexcept = [](u32 mode, u32 param) noexcept {
        return Start{kFacingUp,   kTintDelta,
                     kTintDelta,  kTintDelta,
                     kVoiceFlags, static_cast<u8>(param),
                     0u,          static_cast<u8>(mode + 1u)};
    };

    bool (*blocked)(PathProbe) noexcept = [](PathProbe probe) noexcept {
        const u32 index = static_cast<u32>(probe.find(probe.x, probe.y, 1)) & kByteMask;
        if (index != kByteMask) probe.signal(index);

        const auto base_x = static_cast<i32>(static_cast<u32>(probe.x) & kWholeFixedMask);
        const auto base_y = static_cast<i32>(static_cast<u32>(probe.y) & kWholeFixedMask);
        const i32 cell_x = static_cast<i16>(static_cast<u16>(static_cast<u32>(base_x) >> kFixedShift));
        const i32 cell_y = static_cast<i16>(static_cast<u16>(static_cast<u32>(base_y) >> kFixedShift));
        const i32 next_x = static_cast<i16>(static_cast<u16>(cell_x) + 1u);
        const i32 next_y = static_cast<i16>(static_cast<u16>(cell_y) + 1u);
        const auto one_x = static_cast<i32>(static_cast<u32>(base_x) + kFixedOne);
        const auto one_y = static_cast<i32>(static_cast<u32>(base_y) + kFixedOne);

        if (probe.solid(cell_x, cell_y)) return true;
        const i32 dist0 = static_cast<i16>(probe.height(base_x, base_y));
        if (probe.solid(next_x, cell_y)) return true;
        const i32 dist1 = static_cast<i16>(probe.height(one_x, base_y));
        if (probe.solid(cell_x, next_y)) return true;
        const i32 dist2 = static_cast<i16>(probe.height(base_x, one_y));
        if (probe.solid(next_x, next_y)) return true;
        const i32 dist3 = static_cast<i16>(probe.height(one_x, one_y));
        return dist0 != dist1 || dist0 != dist2 || dist0 != dist3;
    };

private:
    // The high bytes retain their slot even if an aligned edge skips a neighbour.
    static void VisitCells(i32 fixed_x, i32 fixed_y, auto visit) noexcept {
        const i32 x = fixed_x >> kFixedShift;
        const i32 y = fixed_y >> kFixedShift;
        const bool right = static_cast<u16>(fixed_x) != 0u;
        const bool below = static_cast<u16>(fixed_y) != 0u;
        const auto nx = static_cast<i16>(x + 1);
        const auto ny = static_cast<i16>(y + 1);
        visit(x, y, 0u);
        if (right) visit(nx, y, kShiftRightCell);
        if (below) visit(x, ny, kShiftBelowCell);
        if (right && below) visit(nx, ny, kShiftDiagCell);
    }

public:
    u32 (*claim)(i32, i32, CellEffects) noexcept = [](i32 fixed_x, i32 fixed_y, CellEffects fx) noexcept {
        u32 saved{};
        VisitCells(fixed_x, fixed_y, [&](i32 x, i32 y, u32 shift) {
            fx.height_set(x, y, kBlockHeight);
            saved |= (fx.cell_get(x, y) & kByteMask) << shift;
            fx.cell_set(x, y, kBlockCode);
        });
        return saved;
    };

    void (*release)(i32, i32, u32, CellEffects) noexcept = [](i32 fixed_x, i32 fixed_y, u32 saved,
                                                              CellEffects fx) noexcept {
        VisitCells(fixed_x, fixed_y, [&](i32 x, i32 y, u32 shift) {
            fx.height_set(x, y, 0u);
            fx.cell_set(x, y, (saved >> shift) & kByteMask);
        });
    };

    [[nodiscard]] bool Valid() const noexcept {
        return solid && push_response && push && slide && shatter && start && blocked && claim && release;
    }
};

} // namespace bof3
