#pragma once

// [bof3:arena.emitai] Clean-room Contest of Champions Emitai match rules (SCENA05 / BOSS021).
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::emitai_match {

inline constexpr u32 kMsgEmitaiAlt = 34u;
inline constexpr u32 kMsgEmitaiMain = 32u;

inline constexpr u8 kSubConfirmMain = 2u;
inline constexpr u8 kSubCancel = 5u;
inline constexpr u8 kSubBeginIntro = 6u;
inline constexpr u8 kSubWaitIntroWarp = 7u;
inline constexpr u8 kSubStartSweep = 8u;
inline constexpr u8 kSubSweepWaitCue1 = 9u;
inline constexpr u8 kSubSweepWaitCue5 = 10u;
inline constexpr u8 kSubSweepLoop = 11u;
inline constexpr u8 kSubSweepBgm = 12u;
inline constexpr u8 kSubSweepReface = 15u;
inline constexpr u8 kSubSweepEndSe = 16u;
inline constexpr u8 kSubMatchEnter = 21u;
inline constexpr u8 kSubMatchArena = 22u;
inline constexpr u8 kSubMatchBattle = 24u;
inline constexpr u8 kSubMatchWon = 25u;
inline constexpr u8 kSubFinishFace = 26u;
inline constexpr u8 kSubFinishOuter = 27u;
inline constexpr u8 kSubFinishScroll = 28u;
inline constexpr u8 kSubFinishEndFace = 29u;
inline constexpr u8 kSubFinishClose = 30u;

inline constexpr u8 kVarAcceptMatch = 3u;
inline constexpr u8 kVarCue5 = 5u;
inline constexpr u8 kVarCue6 = 6u;
inline constexpr u8 kVarCue10 = 0x0Au;
inline constexpr u8 kVarCue14 = 0x0Eu;
inline constexpr u8 kVarCue15 = 0x0Fu;
inline constexpr u8 kVarCue16 = 0x10u;
inline constexpr u8 kVarCue17 = 0x11u;
inline constexpr u8 kVarCue21 = 0x15u;

inline constexpr u32 kFlagEmitaiIntro = 0x28u;
inline constexpr u32 kFlagEmitaiReface = 0x29u;
inline constexpr u32 kFlagEmitaiEnter = 0x2Au;
inline constexpr u32 kFlagEmitaiEndFace = 0x2Bu;
inline constexpr u32 kFlagEmitaiScroll = 0x2Cu;
inline constexpr u32 kFlagEmitaiCleared = 0x3Cu;

inline constexpr u32 kSeEmitaiCue = 8u;
inline constexpr u32 kSeEmitaiSweepEnd = 9u;
inline constexpr u16 kSweepTimeoutTicks = 200u;
inline constexpr i8 kVoiceSweepTargetMin = 9;
inline constexpr i32 kBgmEmitaiFight = 0x4E;
inline constexpr u8 kPrevEmitaiFinish = 0x4Eu;
inline constexpr u8 kPrevEmitaiOuter = 0x4Fu;
inline constexpr i32 kOuterEntryFlags = 0x88;
inline constexpr i32 kPartyPresetAlt = 8;
inline constexpr i32 kPartyPresetMain = 7;

inline constexpr i32 kFaceTileX53 = 53;
inline constexpr i32 kFaceTileX52 = 52;
inline constexpr i32 kFaceTileY7 = 7;
inline constexpr i32 kFaceTileY9 = 9;
inline constexpr i32 kOuterTileX = 40;
inline constexpr i32 kOuterTileY = 173;
inline constexpr i32 kEnterTileX = 90;
inline constexpr i32 kEnterTileY = 6;
inline constexpr i32 kArenaTileX = 197;
inline constexpr i32 kArenaTileY = 14;

struct EmitaiOps {
    void (*init_voice16)(void* user){};
    void (*sweep_voice16)(void* user){};
    i8 (*voice16_target)(void* user){};
};

void ChangeEmitaiFacing(Host& h, i32 x_tile, i32 y_tile, i32 base_flags, i32 facing1, i32 facing2, bool clear_prev,
                        u8 prev_val = 0u) noexcept;

void StepEmitaiIntro(Host& h, const EmitaiOps& ops) noexcept;

void StepEmitaiSweep(Host& h, const EmitaiOps& ops) noexcept;

void StepEmitaiFinish(Host& h) noexcept;

void StepEmitaiMatchEnd(Host& h) noexcept;

void StepEmitaiFight(Host& h, const EmitaiOps& ops) noexcept;

} // namespace bof3::story::emitai_match
