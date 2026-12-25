#pragma once

// [bof3:yrall_woods.bunyan] Source: SCENA01 (emi/scenario/scena01/00 :: Scene_BunyanPlateBegin)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::bunyan_raid {

inline constexpr u8 kSubEarlyEnd = 3u;
inline constexpr u8 kSubFadeStart = 10u;
inline constexpr u8 kSubFadeDraw = 11u;
inline constexpr u8 kSubFadeExit = 12u;
inline constexpr u8 kSubWarpBunyan = 15u;
inline constexpr u8 kSubWaitRaidMsg = 16u;
inline constexpr u8 kSubSpawnPair = 17u;
inline constexpr u8 kSubActionInput = 18u;
inline constexpr u8 kSubActionAnim = 19u;
inline constexpr u8 kSubActionBranch = 20u;
inline constexpr u8 kSubActionRespawn = 21u;
inline constexpr u8 kSubFinishScroll = 25u;
inline constexpr u8 kSubFinishComplete = 26u;

inline constexpr i32 kBgmRaidStart = 9;
inline constexpr i32 kBgmRaidFade = 10;
inline constexpr u8 kActorRaidA = 0x15u;
inline constexpr u8 kActorRaidB = 0x55u;
inline constexpr u8 kVarEarlyStart = 5u;
inline constexpr i8 kStepEarlyStart = 6;
inline constexpr u8 kVarEarlyStop = 0x0Cu;
inline constexpr u8 kVarEarlyEnd = 0x23u;
inline constexpr u8 kVarEarlyReset = 3u;
inline constexpr u8 kVarFadeDraw = 3u;
inline constexpr u8 kVarFadeExit = 0x1Au;
inline constexpr u8 kVarActionMask = 0x80u;
inline constexpr u8 kMemberFlagBusy = 0x40u;
inline constexpr u32 kSeRaidStrike = 15u;
inline constexpr i32 kScriptRaidStrike = 0x44;
inline constexpr i32 kScriptRaidRecover = 5;
inline constexpr u16 kAnimStrikePc = 0x0Cu;
inline constexpr u8 kVarBranchDone = 6u;
inline constexpr u8 kVarBranchRespawn = 7u;
inline constexpr u8 kVarRespawnCue = 0x1Eu;
inline constexpr u8 kVarRespawnNext = 0x1Fu;
inline constexpr u8 kVarFinishCue = 0x0Fu;
inline constexpr u8 kVar2WarpPreset = 4u;
inline constexpr i32 kPartyPresetRespawn = 5;
inline constexpr i32 kPartyPresetFinish = 6;
inline constexpr u32 kFlagRaidStart = 5u;
inline constexpr u32 kFlagRaidEarly = 6u;
inline constexpr u32 kFlagRaidDone = 7u;
inline constexpr u16 kGameFlagRaidToggle = 0x10u;
inline constexpr i32 kBunyanTileX = 0x32;
inline constexpr i32 kBunyanTileY = 0x12;

struct RaidOps {
    u8 (*chest_flag_4)(void* user){};
    void (*clear_rei_joined)(void* user){};
    void (*spawn_typed)(void* user, u8 type){};
    void (*set_member_flag)(void* user, usize member, u8 mask){};
    void (*clear_member_flag)(void* user, usize member, u8 mask){};
    u16 (*pad_pressed)(void* user){};
    void (*select_script)(void* user, i32 script_id){};
    u16 (*member0_script_pc)(void* user){};
    u8 (*member0_anim_delay)(void* user){};
    u8 (*camera_moving)(void* user){};
};

void SpawnRaidPair(Host& h, const RaidOps& ops) noexcept;

void StepRaidFadeIn(Host& h) noexcept;

void StepRaidEarly(Host& h, const RaidOps& ops) noexcept;

void StepRaidAction(Host& h, const RaidOps& ops) noexcept;

void StepBunyanRaid(Host& h, const RaidOps& ops) noexcept;

} // namespace bof3::story::bunyan_raid
