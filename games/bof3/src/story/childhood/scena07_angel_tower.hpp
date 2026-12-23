#pragma once

#include "chapter_types.hpp"

namespace bof3::story::childhood {

enum class AngelTowerTrigger : u32 {
    None = 0u,
    UrkanTapaArrive,
    UrkanTalkElder,
    GrantGuildLetter,
    UrkanCamp,
    TidalCavesToggleTide,
    TidalCavesEnterInner,
    FairyDolphinBoss,
    AngelTowerTrialOne,
    AngelTowerTrialTwo,
    AngelTowerDoorOpen,
    GarrConfrontation,
    ChildhoodClimaxTimeskip,
};

inline constexpr u32 kAngelFlagDolphinIntro = 0u;
inline constexpr u32 kAngelFlagDolphinDefeated = 1u;
inline constexpr u32 kAngelFlagDolphinCleared = 2u;
inline constexpr u32 kAngelFlagUrkanEntered = 4u;
inline constexpr u32 kAngelFlagUrkanCampDone = 7u;
inline constexpr u32 kAngelFlagGarrBattleStarted = 8u;
inline constexpr u32 kAngelFlagGarrDefeated = 9u;
inline constexpr u32 kAngelFlagUrkanTalked = 10u;
inline constexpr u32 kAngelFlagGuildLetter = 11u;
inline constexpr u32 kAngelFlagTowerDoorOpen = 12u;
inline constexpr u32 kAngelEventTidalCaves = 0x4Fu;

struct TidalCavesState {
    bool high_tide = true;
    u32 cycle_count = 0u;

    void ToggleTide() noexcept;
    [[nodiscard]] bool InnerGatePassable() const noexcept { return !high_tide; }
};

struct AngelTowerTrialState {
    bool trial_one_passed = false;
    bool trial_two_passed = false;
    bool door_opened = false;

    [[nodiscard]] bool DoorReady() const noexcept { return trial_one_passed && trial_two_passed; }
};

struct AngelTowerProgress {
    TidalCavesState tidal{};
    AngelTowerTrialState trials{};
};

[[nodiscard]] bool IsAngelTowerArea(u32 area_id) noexcept;
[[nodiscard]] ChapterBeat StepAngelTower(ChapterState& state, AngelTowerProgress& progress, const StepInput& input);
[[nodiscard]] ChapterBeat TriggerAngelTower(ChapterState& state, AngelTowerProgress& progress,
                                            AngelTowerTrigger trigger);

} // namespace bof3::story::childhood
