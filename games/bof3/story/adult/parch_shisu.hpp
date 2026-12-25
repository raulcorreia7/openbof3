#pragma once

// [bof3:area.parch_shisu] Source: SHISU (emi/etc/shisu/00 :: Shisu_GetToppingSize, Shisu_ScoreDish)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::parch_shisu {

inline constexpr u32 kMsgParchOutro = 64u;

inline constexpr u8 kSubParchIntroWarp = 5u;
inline constexpr u8 kSubParchIntroShow = 6u;
inline constexpr u8 kSubParchIntroEnd = 7u;
inline constexpr u8 kSubParchFadeStart = 10u;
inline constexpr u8 kSubParchFadeWait = 11u;
inline constexpr u8 kSubParchFadeWarp = 12u;
inline constexpr u8 kSubParchFadeShow = 13u;
inline constexpr u8 kSubParchFadeEnd = 14u;
inline constexpr u8 kSubParchBranch = 20u;
inline constexpr u8 kSubParchFailShow = 30u;
inline constexpr u8 kSubParchFailXa1 = 31u;
inline constexpr u8 kSubParchFailXa1Wait = 32u;
inline constexpr u8 kSubParchFailXa2 = 33u;
inline constexpr u8 kSubParchFailXa2Wait = 34u;
inline constexpr u8 kSubParchFailFinish = 35u;
inline constexpr u8 kSubParchOkShow = 40u;
inline constexpr u8 kSubParchOkPlay = 41u;
inline constexpr u8 kSubParchOkFade = 42u;
inline constexpr u8 kSubParchOkBlackout = 43u;
inline constexpr u8 kSubParchOkMsg = 44u;
inline constexpr u8 kSubParchOkOutro = 45u;
inline constexpr u8 kSubParchOkXa = 46u;
inline constexpr u8 kSubParchOkXaWait = 47u;
inline constexpr u8 kSubParchOkFinish = 48u;

inline constexpr i32 kSeqFadeLevel = 4;
inline constexpr i32 kSeqFadeTicks = 0x1E;
inline constexpr i32 kParchCoordX = 0x290000;
inline constexpr i32 kParchCoordY = 0x540000;
inline constexpr i32 kParchOutroCoordY = 0x530000;
inline constexpr u32 kFlagParchIntro = 0x0Au;
inline constexpr u32 kFlagParchOk = 0x0Bu;
inline constexpr u32 kFlagParchDone = 0x0Cu;
inline constexpr u8 kVarParchIntroCue = 7u;
inline constexpr u8 kVarParchEndCue = 3u;
inline constexpr u8 kVarParchFailXa2 = 4u;
inline constexpr u8 kVarParchFailStep = 5u;
inline constexpr u8 kVarParchFailDone = 6u;
inline constexpr u8 kVarParchOkPlay = 5u;
inline constexpr u8 kVarParchOkCueA = 0x0Au;
inline constexpr i32 kXaFailFirst = 7;
inline constexpr i32 kXaFailSecond = 6;
inline constexpr u16 kMaxHpDrain = 0xFFFFu;
inline constexpr i32 kBgmParchOutro = 0x83;

struct ParchOps {
    void (*lose_ryu_adult_hp)(void* user, u16 amount){};
};

void StepParchIntroFade(Host& h) noexcept;

void StepParchIntro(Host& h) noexcept;

void StepParchFailBranch(Host& h, const ParchOps& ops) noexcept;

void StepParchSuccessOutro(Host& h) noexcept;

void StepParchSuccessBranch(Host& h) noexcept;

void StepParchShisu(Host& h, const ParchOps& ops) noexcept;

} // namespace bof3::story::parch_shisu
