#pragma once

#include "chapter_types.hpp"

namespace bof3::story::childhood {

enum class ManorTrigger : u32 {
    None = 0u,
    ApproachGate,
    WallClimb,
    GuardRocky,
    GuardTorast,
    GuardKassen,
    GuardGigo,
    GuardMegaera,
    GuardAlarmPooch,
    PoulWallet,
    GhostHall,
    GhostVault,
    AmalgamBoss,
    RobinHoodZenny,
    SeparateParty,
    BalioSunderCapture,
    BunyanRecovery,
};

inline constexpr u32 kManorFlagApproach = 4u;
inline constexpr u32 kManorFlagCourtyardOpen = 5u;
inline constexpr u32 kManorFlagGateCleared = 6u;
inline constexpr u32 kManorFlagRockyCleared = 7u;
inline constexpr u32 kManorFlagHallVisited = 0x0Du;
inline constexpr u32 kManorFlagVaultVisited = 0x0Eu;
inline constexpr u32 kManorFlagTorastCleared = 0x10u;
inline constexpr u32 kManorFlagKassenCleared = 0x11u;
inline constexpr u32 kManorFlagGigoCleared = 0x12u;
inline constexpr u32 kManorFlagGalleryCleared = 0x13u;
inline constexpr u32 kManorFlagMegaeraCleared = 0x14u;
inline constexpr u32 kManorFlagRoofReached = 0x15u;
inline constexpr u32 kManorFlagBalioCapture = 0x1Du;
inline constexpr u32 kManorFlagBunyanStart = 0x1Eu;
inline constexpr u32 kManorFlagBunyanRecovered = 0x1Fu;
inline constexpr u32 kManorFlagBunyanComplete = 0x20u;
inline constexpr u32 kManorFlagRobinHoodZenny = 0x23u;
inline constexpr u32 kManorFlagWalletReturned = 0x26u;
inline constexpr u32 kManorFlagWalletKept = 0x27u;
inline constexpr u32 kManorFlagAlarmCleared = 0x30u;
inline constexpr u32 kManorFlagAmalgamCleared = 0x36u;
inline constexpr i64 kRobinHoodZennyReward = 50;

[[nodiscard]] bool IsManorArea(u32 area_id) noexcept;
[[nodiscard]] ChapterBeat StepManor(ChapterState& state, const StepInput& input);
[[nodiscard]] ChapterBeat TriggerManor(ChapterState& state, ManorTrigger trigger);

} // namespace bof3::story::childhood
