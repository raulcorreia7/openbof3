#pragma once

// [bof3:mcneil_manor.approach] Source: SCENA02 (emi/scenario/scena02/00 :: Scene_CheckManorStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::mcneil_approach {

inline constexpr u32 kMsgMcneil = 54u;

inline constexpr u8 kSubMcneilStopSeq = 3u;
inline constexpr u8 kSubMcneilPlayBgm = 4u;
inline constexpr u8 kSubMcneilWarpOut = 5u;
inline constexpr u8 kSubMcneilFinish = 6u;
inline constexpr u8 kSubMcneilSeedA = 10u;
inline constexpr u8 kSubMcneilSeedB = 11u;
inline constexpr u8 kSubMcneilBranch = 12u;
inline constexpr u8 kSubMcneilDlgA = 13u;
inline constexpr u8 kSubMcneilDlgAWait = 14u;
inline constexpr u8 kSubMcneilDlgAConfirm = 15u;
inline constexpr u8 kSubMcneilDlgB = 16u;
inline constexpr u8 kSubMcneilDlgBWait = 17u;
inline constexpr u8 kSubMcneilDlgBConfirm = 18u;

inline constexpr i32 kMcneilTileX = 0x15;
inline constexpr i32 kMcneilTileY = 0x13;
inline constexpr i16 kCamStepOffsetZ = -0x80;
inline constexpr u8 kCamPanTicks = 0x14u;
inline constexpr u8 kVarMcneilCue4 = 4u;
inline constexpr u8 kVarMcneilCue6 = 6u;
inline constexpr u8 kVarMcneilCue0B = 0x0Bu;
inline constexpr u8 kVarMcneilCue0C = 0x0Cu;
inline constexpr u8 kVarMcneilCue0D = 0x0Du;
inline constexpr u8 kVarMcneilCue0E = 0x0Eu;
inline constexpr u8 kVarMcneilCue13 = 0x13u;
inline constexpr u8 kVarMcneilCue1E = 0x1Eu;
inline constexpr u8 kVarMcneilCue28 = 0x28u;
inline constexpr u8 kVar3ConfirmA = 0x14u;
inline constexpr u8 kVar3ConfirmB = 0x19u;
inline constexpr u32 kFlagMcneilWarp = 0x3Au;
inline constexpr u32 kFlagMcneilDone = 0x3Bu;
inline constexpr u32 kFlagMcneilBranchA = 0x3Cu;
inline constexpr u32 kFlagMcneilBranchB = 0x3Du;
inline constexpr i32 kScriptLeadA = 0x92;
inline constexpr i32 kScriptLeadB = 0x93;

struct McneilOps {
    void (*step_camera_offset_z)(void* user, i16 delta, i16 reset_value, bool reset){};
    void (*seed_lead_actor)(void* user, i32 script_id){};
};

void FinishBranch(Host& h, u32 flag_bit, bool clear_var0, bool clear_var3) noexcept;

void StepMcneilOpening(Host& h, const McneilOps& ops) noexcept;

void StepConfirmBranch(Host& h, bool clear_var0, bool clear_var3_on_19) noexcept;

void StepMcneilDialogs(Host& h) noexcept;

void StepMcneilBranches(Host& h, const McneilOps& ops) noexcept;

void StepMcneil(Host& h, const McneilOps& ops) noexcept;

} // namespace bof3::story::mcneil_approach
