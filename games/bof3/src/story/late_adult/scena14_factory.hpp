#pragma once

#include "late_adult_types.hpp"

namespace bof3::story::late_adult {

// Container Yard trigger state (area146_13.c: Area_ContainerYardCheckTrigger).
inline constexpr u32 kEventContainerYardReady = 51u;
inline constexpr i32 kContainerYardMinX = 68;
inline constexpr i32 kContainerYardMinY = 42;
inline constexpr i32 kContainerYardSpan = 3;

struct ContainerYardState {
    bool trigger_activated = false;
    bool event_2c_started = false;
};

// Colony mirror-laser puzzle state (area145_14.c: Area_LaserTraceOrigin/Mirror0..2).
enum class LaserResult : u8 {
    MissOrHit = 0u, // Returns 0 when final mirror directs beam into the receiver.
    Tracing = 1u,   // Beam is still propagating or blocked before receiver.
    TimedOut = 2u,  // Beam missed the receiver or exceeded frame 56.
};

struct MirrorStep {
    u8 heading{};
    u8 duration{};
    u8 next_stage{};
    u8 pad{};
};

struct ColonyLaserState {
    static constexpr u16 kMaxTraceFrame = 56u;

    u8 mirror0_dir = 0u;
    u8 mirror1_dir = 0u;
    u8 mirror2_dir = 0u;
    u16 trace_frame = 0u;
    bool firing = false;
    bool receiver_hit = false;
    bool barrier_cleared = false;
};

struct FactoryState {
    ContainerYardState yard{};
    ColonyLaserState laser{};
    bool entered_factory = false;
    bool entered_oasis = false;
    bool oasis_rest_done = false;
    bool ready_for_dragnier = false;
};

// SCENA14 logical chapter: Container Yard trigger (area146_13.c), Colony
// 3-mirror laser calibration (area145_14.c), and Oasis arrival (reusing
// domain::scenario::desert_lift::StepOasis).
class FactoryChapter {
public:
    static void Reset(FactoryState& state) noexcept;

    [[nodiscard]] static bool CheckContainerYardTrigger(FactoryState& state, LateAdultContext& ctx,
                                                        const ChapterCallbacks& cb, u8 cell_type, i32 x_int, i32 y_int,
                                                        u8 facing) noexcept;

    static void RotateColonyMirror(FactoryState& state, u8 mirror_index, u8 dir) noexcept;

    [[nodiscard]] static LaserResult TraceColonyLaser(u16 frame, u8 mirror0_dir, u8 mirror1_dir,
                                                      u8 mirror2_dir) noexcept;

    [[nodiscard]] static LaserResult StepColonyLaser(FactoryState& state, LateAdultContext& ctx,
                                                     const ChapterCallbacks& cb) noexcept;

    static void StartColonyLaser(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                              u16 area_id, u8 cell_type) noexcept;

    [[nodiscard]] static ChapterStatus StepOasisArrival(FactoryState& state, LateAdultContext& ctx,
                                                        const ChapterCallbacks& cb) noexcept;

    [[nodiscard]] static ChapterStatus Step(FactoryState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept;
};

} // namespace bof3::story::late_adult
