#pragma once

#include "late_adult_types.hpp"

namespace bof3::story::late_adult {

// Container Yard crane puzzle (area 146).
enum class CraneMove : u8 {
    Left = 0u,
    Right = 1u,
    Up = 2u,
    Down = 3u,
    GrabOrDrop = 4u,
};

struct ContainerYardState {
    static constexpr i32 kGridWidth = 5;
    static constexpr i32 kGridHeight = 4;
    static constexpr i32 kTargetX = 4;
    static constexpr i32 kTargetY = 0;

    i32 crane_x = 0;
    i32 crane_y = 2;
    i32 container_x = 1;
    i32 container_y = 2;
    bool holding_container = false;
    bool gate_unlocked = false;
    bool power_lock_released = false;
    u32 moves_taken = 0u;
};

// Colony / Factory teleporter calibration (areas 138-140, 145).
struct TeleporterCalibration {
    static constexpr i32 kTargetFreq = 7;
    static constexpr i32 kTargetPhase = 3;
    static constexpr i32 kTargetGain = 5;

    i32 freq = 0;
    i32 phase = 0;
    i32 gain = 0;
    bool calibrated = false;
    bool override_enabled = false;
};

struct FactoryState {
    ContainerYardState yard{};
    TeleporterCalibration teleporter{};
    bool entered_factory = false;
    bool entered_oasis = false;
    bool oasis_rest_done = false;
    bool ready_for_dragnier = false;
};

// SCENA14 logical chapter: Container Yard crane puzzle, Factory/Colony teleporter
// calibration, and Oasis arrival (reusing domain::scenario::desert_lift::StepOasis).
class FactoryChapter {
public:
    static void Reset(FactoryState& state) noexcept;

    [[nodiscard]] static bool MoveCrane(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                        CraneMove move) noexcept;

    [[nodiscard]] static bool AdjustTeleporter(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                               i32 freq, i32 phase, i32 gain) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                              u16 area_id, u8 cell_type) noexcept;

    [[nodiscard]] static ChapterStatus StepOasisArrival(FactoryState& state, LateAdultContext& ctx,
                                                        const ChapterCallbacks& cb) noexcept;

    [[nodiscard]] static ChapterStatus Step(FactoryState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept;
};

} // namespace bof3::story::late_adult
