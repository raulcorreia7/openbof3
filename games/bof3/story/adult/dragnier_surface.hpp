#pragma once

// [bof3:dragnier.surface] Source: SCENA13 (emi/scenario/scena13/00 :: Scene_Scenario13TestStepTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::dragnier_surface {

inline constexpr u32 kMsgDragnierA = 20u;
inline constexpr u32 kMsgDragnierB = 38u;
inline constexpr u32 kMsgDragnierC = 42u;

inline constexpr u8 kSubSetup = 0u;
inline constexpr u8 kSubWaitCamCue = 1u;
inline constexpr u8 kSubWaitCamActor = 2u;
inline constexpr u8 kSubWarpOverlook = 3u;
inline constexpr u8 kSubWarpPlaza = 4u;
inline constexpr u8 kSubWaitPlazaFade = 5u;
inline constexpr u8 kSubDelayCut = 6u;
inline constexpr u8 kSubWaitCutActor = 7u;
inline constexpr u8 kSubSpawnNpc = 8u;
inline constexpr u8 kSubFadeToMsg = 9u;
inline constexpr u8 kSubWaitBlackout = 10u;
inline constexpr u8 kSubDelayMsgA = 11u;
inline constexpr u8 kSubAfterMsgA = 12u;
inline constexpr u8 kSubFadeInMid = 13u;
inline constexpr u8 kSubWaitMidFade = 14u;
inline constexpr u8 kSubFinishMid = 15u;
inline constexpr u8 kSubMsgB = 20u;
inline constexpr u8 kSubWaitMsgB = 21u;
inline constexpr u8 kSubAfterMsgCTrigger = 25u;
inline constexpr u8 kSubWarpEnding = 26u;
inline constexpr u8 kSubWaitMsgC = 27u;
inline constexpr u8 kSubAfterMsgC = 28u;
inline constexpr u8 kSubWaitFinalCue = 29u;
inline constexpr u8 kSubFinishLate = 30u;

inline constexpr u8 kVarCamCue = 7u;
inline constexpr u8 kVarOverlookCue = 0x0Eu;
inline constexpr u8 kVarPlazaCue = 0x0Du;
inline constexpr u8 kVarSpawnNpcCue = 0x0Bu;
inline constexpr u8 kVarFadeOutCue = 0x0Cu;
inline constexpr u8 kVarLateFinishCue = 0x0Au;

inline constexpr u32 kFlagStage11 = 0x11u;
inline constexpr u32 kFlagStage12 = 0x12u;
inline constexpr u32 kFlagStage14 = 0x14u;
inline constexpr u32 kFlagStage15 = 0x15u;
inline constexpr u32 kFlagStage16 = 0x16u;
inline constexpr u32 kFlagLayer20 = 0x20u;
inline constexpr u32 kFlagLayer21 = 0x21u;
inline constexpr u32 kFlagLayer22 = 0x22u;
inline constexpr u16 kGameFlagSceneLock = 0x10u;
inline constexpr u16 kFadeWaitTicks = 60u;
inline constexpr u8 kCamLayer20 = 0x20u;
inline constexpr u8 kActorTypeElderGuide = 0x81u;
inline constexpr u32 kSeMsgReveal = 5u;
inline constexpr i16 kCutCamAngleX = -0x1CE;
inline constexpr i16 kCutCamOffsetZ = -0x780;

inline constexpr i32 kStartX = 0x3A8000;
inline constexpr i32 kStartY = 0x1F8000;
inline constexpr i32 kOverlookX = 0x98000;
inline constexpr i32 kOverlookY = 0x518000;
inline constexpr i32 kOverlookEntry = 0x28;
inline constexpr i32 kPlazaX = 0x350000;
inline constexpr i32 kPlazaY = 0x330000;
inline constexpr i32 kMidEndX = 0x90000;
inline constexpr i32 kMidEndY = 0x4C0000;
inline constexpr i32 kLateWarpX = 0x78000;
inline constexpr i32 kLateWarpY = 0x508000;
inline constexpr i32 kLateWarpEntry = 0x88;
inline constexpr i32 kFinalWarpX = 0xC8000;
inline constexpr i32 kFinalWarpY = 0x218000;
inline constexpr i32 kFinalWarpEntry = 0x89;
inline constexpr i32 kLateScenarioId = 7;

struct DragnierOps {
    u8 (*actor_slot)(void* user){};
    void (*set_actor_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_cam_current)(void* user, u8 slot, i32 angle_z, u8 layer){};
    void (*spawn_cut_actor)(void* user, u8 slot){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 type){};
    void (*set_cam_tilt)(void* user, i16 angle_x, i16 offset_z){};
    void (*snap_member2_from_script_actor)(void* user){};
};

void StepDragnierEarlyCut(Host& h, const DragnierOps& ops) noexcept;

void StepDragnierEarly(Host& h, const DragnierOps& ops) noexcept;

void StepDragnierMidFade(Host& h) noexcept;

void StepDragnierMid(Host& h, const DragnierOps& ops) noexcept;

void StepDragnierLateEnd(Host& h) noexcept;

void StepDragnierLate(Host& h, const DragnierOps& ops) noexcept;

void StepDragnierSurface(Host& h, const DragnierOps& ops) noexcept;

} // namespace bof3::story::dragnier_surface
