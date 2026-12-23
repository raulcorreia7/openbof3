#pragma once

#include "chapter_types.hpp"

namespace bof3::story::childhood {

enum class ContestTrigger : u32 {
    None = 0u,
    RegisterContest,
    SwapPartnerMomo,
    SwapPartnerPeco,
    PreliminaryClaw,
    PreliminaryCawer,
    PreliminaryPatrio,
    EmitaiMatch,
    GarrMatch,
    ContestEnding,
    GarrJoins,
    MaekyssBully,
    MaekyssStallionBoss,
};

inline constexpr u32 kContestFlagSwapMomo = 0x16u;
inline constexpr u32 kContestFlagSwapPeco = 0x17u;
inline constexpr u32 kContestFlagRegistered = 0x1Du;
inline constexpr u32 kContestFlagClawCleared = 0x1Eu;
inline constexpr u32 kContestFlagCawerCleared = 0x1Fu;
inline constexpr u32 kContestFlagPatrioCleared = 0x20u;
inline constexpr u32 kContestFlagPrelimsDone = 0x22u;
inline constexpr u32 kContestFlagEmitaiIntro = 0x28u;
inline constexpr u32 kContestFlagEmitaiCleared = 0x3Cu;
inline constexpr u32 kContestFlagGarrIntro = 0x2Du;
inline constexpr u32 kContestFlagGarrDefeated = 0x2Fu;
inline constexpr u32 kContestFlagGarrCleared = 0x3Du;
inline constexpr u32 kContestFlagEndingStarted = 0x30u;
inline constexpr u32 kContestFlagEndingPhase = 0x31u;
inline constexpr u32 kContestFlagEndingComplete = 0x32u;
inline constexpr u32 kMaekyssFlagStallionCleared = 0u;
inline constexpr u32 kMaekyssFlagBridgeCrossed = 1u;

[[nodiscard]] bool IsContestArea(u32 area_id) noexcept;
[[nodiscard]] ChapterBeat StepContest(ChapterState& state, const StepInput& input);
[[nodiscard]] ChapterBeat TriggerContest(ChapterState& state, ContestTrigger trigger);

} // namespace bof3::story::childhood
