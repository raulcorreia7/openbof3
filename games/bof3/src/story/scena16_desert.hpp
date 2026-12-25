#pragma once

#include "late_adult_types.hpp"

namespace bof3::story::late_adult {

// Authentic Desert of Death clock and reserve constants (area189_13.c).
// 0x000..0x1AF = Night (stars visible, 1 water/step), 0x1B0..0x1DF = Dawn,
// 0x1E0..0x38F = Day (3 water/step), 0x390..0x3BF = Dusk.
inline constexpr u16 kDesertDawnTick = 0x1B0u;
inline constexpr u16 kDesertDayTick = 0x1E0u;
inline constexpr u16 kDesertDuskTick = 0x390u;
inline constexpr u16 kDesertDayLength = 0x3C0u;
inline constexpr u16 kDesertInitialWater = 0xF0u;
inline constexpr u16 kDesertPhaseWaterBonus = 8u;
inline constexpr u16 kDesertDayWaterDrain = 3u;
inline constexpr u16 kDesertNightWaterDrain = 1u;

// Desert bounds and landmark coordinates in cell units (area189_13.c).
inline constexpr i32 kDesertMinX = 10;
inline constexpr i32 kDesertMaxX = 30;
inline constexpr i32 kDesertMinY = 14;
inline constexpr i32 kDesertMaxY = 24;
inline constexpr i32 kDesertManmoMinX = 22;
inline constexpr i32 kDesertManmoMaxX = 23;
inline constexpr i32 kDesertManmoMaxY = 16;

// Star compass angular units match the 12-bit retail circle (4096 = 360 deg).
inline constexpr i32 kDesertCircleUnits = 4096;
inline constexpr i32 kDesertCircleMask = 0xFFFu;
inline constexpr i32 kNorthStarOffset = 0x200;   // +ANGLE_45
inline constexpr i32 kEveningStarOffset = 0x400; // +ANGLE_90
inline constexpr i32 kFakeStarOffset = -0x200;   // -ANGLE_45

enum class DesertTimeOfDay : u8 {
    Day = 0u,
    Dusk = 1u,
    Night = 2u,
    Dawn = 3u,
};

enum class StarKind : u8 {
    NorthStar = 0u,
    EveningStar = 1u,
    FakeStar = 2u,
    OasisGlow = 3u,
};

struct StarBearing {
    StarKind kind = StarKind::NorthStar;
    i32 screen_x = 0;
    i32 screen_y = 0;
    bool visible = false;
};

struct StarField {
    StarBearing north{};
    StarBearing evening{};
    StarBearing fake{};
    StarBearing oasis_glow{};
};

inline constexpr i32 kDesertInitialCellX = 0x18;
inline constexpr i32 kDesertInitialCellY = 0x17;

struct DesertState {
    i32 cell_x = kDesertInitialCellX;
    i32 cell_y = kDesertInitialCellY;
    i32 camera_angle_z = 0;
    u16 clock = 0u;
    u16 water_reserve = kDesertInitialWater;
    u16 days_elapsed = 0u;
    u8 thirst_steps = 0u;
    u8 drain_counter = 0u;
    u32 encounters_taken = 0u;
    u32 hp_drains = 0u;
    u32 fatigue_events = 0u;
    bool is_night = false;
    bool oasis_prompt_open = false;
    bool camp_prompt_open = false;
    bool horis_encountered = false;
    bool rakda_meat_awarded = false;
    bool manmo_triggered = false;
    bool manmo_defeated = false;
    bool crossed_desert = false;
};

// SCENA16 logical chapter: authentic Desert of Death star-navigation simulation,
// day/night heat & water flask depletion, camp oasis prompts, Horis encounter,
// and Manmo boss fight.
class DesertChapter {
public:
    static void Reset(DesertState& state) noexcept;

    [[nodiscard]] static DesertTimeOfDay ClassifyTimeOfDay(u16 clock) noexcept;

    [[nodiscard]] static StarField ComputeStarBearings(i32 cell_x, i32 cell_y, i32 camera_angle_z) noexcept;

    static void BeginCrossingFromOasis(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                       bool wait_for_night) noexcept;

    static void StepTravel(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb, i32 dx,
                           i32 dy) noexcept;

    static void AnswerOasisReturnPrompt(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                        bool return_to_oasis) noexcept;

    static void AnswerCampPrompt(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                 bool rest_at_camp) noexcept;

    static void EncounterHoris(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    static void ReportManmoVictory(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                              u16 area_id) noexcept;

    [[nodiscard]] static ChapterStatus Step(DesertState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept;
};

} // namespace bof3::story::late_adult
