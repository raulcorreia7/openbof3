#pragma once

// [bof3:black_ship] Source: SCENA11 / SCENA12 (emi/scenario/scena12/00 :: Scene_Scenario12TestStepTrigger,
// Scene_CheckBoostConsole)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::shisu_voyage {

inline constexpr u32 kMsgBoatA = 6u;
inline constexpr u32 kMsgBoatB = 7u;
inline constexpr u32 kMsgMissingIngredients = 53u;

inline constexpr u8 kSubShisuCheck = 10u;
inline constexpr u8 kSubShisuMissing = 11u;
inline constexpr u8 kSubShisuMissingWait = 12u;
inline constexpr u8 kSubShisuCook = 15u;
inline constexpr u8 kSubShisuCookWait = 16u;

inline constexpr u8 kSubBoatWarp = 3u;
inline constexpr u8 kSubBoatArrival = 4u;
inline constexpr u8 kSubBoatStep5 = 5u;
inline constexpr u8 kSubBoatStep6 = 6u;
inline constexpr u8 kSubBoatStep7 = 7u;
inline constexpr u8 kSubBoatDeck = 8u;
inline constexpr u8 kSubBoatDeck2 = 9u;
inline constexpr u8 kSubBoatScroll = 10u;
inline constexpr u8 kSubBoatCamWait = 11u;
inline constexpr u8 kSubBoatFadeOut = 12u;
inline constexpr u8 kSubBoatBlackout = 13u;
inline constexpr u8 kSubBoatReturn = 14u;
inline constexpr u8 kSubBoatFinish = 15u;
inline constexpr u8 kSubBoatMsgA = 0x32u;
inline constexpr u8 kSubBoatMsgWait = 0x33u;
inline constexpr u8 kSubBoatMsgB = 0x3Cu;

inline constexpr i32 kShisuPresetInit = 4;
inline constexpr i32 kShisuPresetCook = 5;
inline constexpr u8 kVarShisuDone = 6u;
inline constexpr u8 kVarShisuCookDone = 5u;
inline constexpr u32 kFlagShisuInit = 6u;
inline constexpr u32 kFlagShisuDone = 9u;

inline constexpr i32 kBoatPresetDownLeft = 3;
inline constexpr i32 kBoatPresetUpLeft = 4;
inline constexpr i32 kBoatDeckX = 0x50000;
inline constexpr i32 kBoatDeckY = 0x5D0000;
inline constexpr i32 kBoatArrivalX = 0x190000;
inline constexpr i32 kBoatArrivalY = 0x190000;
inline constexpr u8 kPrevBoatArrival = 0x92u;
inline constexpr i32 kBoatMidX = 0x200000;
inline constexpr i32 kBoatMidY = 0x2F0000;
inline constexpr i32 kBoatReturnX = 0x70000;
inline constexpr i32 kBoatReturnY = 0x5C0000;
inline constexpr i32 kBoatScrollAdvance = 0x498;
inline constexpr u8 kVarBoatCue3 = 3u;
inline constexpr u8 kVarBoatDoneCue = 0x14u;
inline constexpr u32 kFlagBoatStep0 = 0u;
inline constexpr u32 kFlagBoatStep1 = 1u;
inline constexpr u32 kFlagBoatStep2 = 2u;
inline constexpr u32 kFlagBoatStep4 = 4u;
inline constexpr u32 kFlagBoatArrival = 5u;

struct ShisuOps {
    u16 (*item_count)(void* user, u32 category, u32 item_id, i32 mode){};
};

struct BoatOps {
    u8 (*lead_facing)(void* user){};
    void (*reset_camera_offset_y)(void* user){};
    u8 (*camera_moving)(void* user){};
};

bool HasAllShisuIngredients(Host& h, const ShisuOps& ops) noexcept;

void StepShisuCook(Host& h) noexcept;

void StepShisuIngredients(Host& h, const ShisuOps& ops) noexcept;

void StepBoatVoyageFade(Host& h) noexcept;

void StepBoatVoyageEarly(Host& h, const BoatOps& ops) noexcept;

void StepBoatVoyageEnd(Host& h) noexcept;

void StepBoatVoyageLate(Host& h, const BoatOps& ops) noexcept;

void StepBoatVoyage(Host& h, const BoatOps& ops) noexcept;

void StepBoatArrival(Host& h) noexcept;

} // namespace bof3::story::shisu_voyage
