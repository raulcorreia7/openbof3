#pragma once

#include "chapter_types.hpp"

namespace bof3::story::childhood {

enum class TowerTrigger : u32 {
    None = 0u,
    IntroCutscene,
    FlipTrapSwitch,
    UnlockRocketPad,
    LaunchRocket,
    MomoJoins,
    DumpValveA,
    DumpValveB,
    DumpMutantBoss,
    PlantPeachBirth,
    PlantCampDeparture,
    FactoryBossRevisit,
};

inline constexpr u32 kTowerFlagIntro = 0u;
inline constexpr u32 kTowerFlagOutsideSeen = 1u;
inline constexpr u32 kTowerFlagTrapTriggered = 2u;
inline constexpr u32 kTowerFlagTrapCleared = 3u;
inline constexpr u32 kTowerFlagFloorPassed = 4u;
inline constexpr u32 kTowerFlagTopReached = 6u;
inline constexpr u32 kTowerFlagRocketLaunched = 7u;
inline constexpr u32 kTowerFlagRocketLanded = 0x0Cu;

inline constexpr u32 kDumpFlagMutantCleared = 5u;
inline constexpr u32 kDumpFlagGateCleared = 6u;
inline constexpr u32 kDumpEventValveA = 0x25u;
inline constexpr u32 kDumpEventValveB = 0x26u;
inline constexpr u32 kPlantFlagPecoBorn = 0x0Eu;
inline constexpr u32 kPlantFlagComplete = 0x0Fu;
inline constexpr u32 kPlantFlagCampDone = 0x2Eu;

struct TowerTrapState {
    bool entry_plate_triggered = false;
    bool switch_disarmed = false;
    bool rocket_pad_unlocked = false;
    bool valve_a_open = false;
    bool valve_b_open = false;

    [[nodiscard]] bool RocketReady() const noexcept { return switch_disarmed && rocket_pad_unlocked; }
    [[nodiscard]] bool DumpValvesOpen() const noexcept { return valve_a_open && valve_b_open; }
};

[[nodiscard]] bool IsTowerArea(u32 area_id) noexcept;
[[nodiscard]] ChapterBeat StepTower(ChapterState& state, TowerTrapState& traps, const StepInput& input);
[[nodiscard]] ChapterBeat TriggerTower(ChapterState& state, TowerTrapState& traps, TowerTrigger trigger);

} // namespace bof3::story::childhood
