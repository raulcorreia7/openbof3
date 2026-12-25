#pragma once

// [bof3:caer_xhan.lift] Source: SCENA14 (emi/scenario/scena14/00 :: Scene_Scenario14TestStepTrigger)
#include <bof3/story/adult/desert_oasis.hpp>
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::desert_lift {

inline constexpr u32 kMsgLiftStart = 1u;
inline constexpr u32 kMsgLiftEnd = 2u;
inline constexpr u32 kMsgLiftPrompt = 20u;

inline constexpr u8 kSubLiftSetupParty = 10u;
inline constexpr u8 kSubLiftWaitFadeCue = 11u;
inline constexpr u8 kSubLiftPromptMsg = 12u;
inline constexpr u8 kSubLiftWaitPrompt = 13u;
inline constexpr u8 kSubLiftBoard = 14u;
inline constexpr u8 kSubLiftRideFadeIn = 15u;
inline constexpr u8 kSubLiftRideMsg = 16u;
inline constexpr u8 kSubLiftRideScroll = 17u;
inline constexpr u8 kSubLiftRideCam = 18u;
inline constexpr u8 kSubLiftRideFadeOut = 19u;
inline constexpr u8 kSubLiftEndMsg = 20u;
inline constexpr u8 kSubLiftEndWaitMsg = 21u;
inline constexpr u8 kSubLiftEndWarp = 22u;
inline constexpr u8 kSubLiftEndFadeIn = 23u;
inline constexpr u8 kSubLiftEndFinish = 24u;

inline constexpr i32 kLiftPartyPreset = 3;
inline constexpr u8 kVar3FadeCue = 0x18u;
inline constexpr u8 kVar3WarpCue = 0x20u;
inline constexpr u8 kVar3FinishCue = 0x31u;
inline constexpr u32 kEventLiftBoarded = 0x46u;
inline constexpr u32 kFlagLiftSetup = 0x10u;
inline constexpr u32 kFlagLiftDone = 0x11u;
inline constexpr u8 kPrevLiftBoard = 0x27u;
inline constexpr i32 kStationEntryFlags = 0x8A;
inline constexpr i32 kBgmStationArrival = 0x8C;
inline constexpr u16 kLiftRideWaitTicks = 80u;
inline constexpr i16 kLiftCamSetupX = -0x344;
inline constexpr i16 kLiftCamSetupZ = 0x284;
inline constexpr i16 kLiftCamSecondX = -0x2AA;
inline constexpr u8 kLiftCamSetupLayer = 0x98u;
inline constexpr i16 kLiftCamRideX = -0x4BA;
inline constexpr i16 kLiftCamRideZ = 0x360;
inline constexpr u8 kLiftCamRideLayer = 0x78u;
inline constexpr i32 kLiftSetupTileX = 24;
inline constexpr i32 kLiftSetupHalfY = 38;
inline constexpr i32 kLiftBoardTileX = 28;
inline constexpr i32 kLiftBoardTileY = 12;
inline constexpr i32 kStationTileX = 40;
inline constexpr i32 kStationTileY = 99;

struct LiftOps {
    u8 (*spawn_lift_camera)(void* user, i16 angle_x, i16 angle_z, u8 layer){};
    void (*set_scene_event_flag)(void* user, u32 bit){};
    u8 (*actor_slot)(void* user){};
    void (*set_actor_slot)(void* user, u8 slot){};
    void (*spawn_lift_actor)(void* user, u8 slot){};
    void (*set_lift_actor_mode)(void* user, u8 slot, u8 mode){};
    void (*halve_camera_speed)(void* user){};
    void (*bgm_request)(void* user, i32 id){};
    u8 (*emi_ready)(void* user){};
    void (*wrap_lift_scroll)(void* user){};
};

void StepCaerXhanLiftRide(Host& h, const LiftOps& ops) noexcept;

void StepCaerXhanLiftEnd(Host& h, const LiftOps& ops) noexcept;

void StepCaerXhanLiftSetup(Host& h, const LiftOps& ops) noexcept;

void StepCaerXhanLift(Host& h, const LiftOps& ops) noexcept;

} // namespace bof3::story::desert_lift
