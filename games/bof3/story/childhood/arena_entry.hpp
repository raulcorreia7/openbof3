#pragma once

// [bof3:arena.entry] Source: SCENA05 (emi/scenario/scena05/00 :: Scene_CheckContestStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::arena_entry {

inline constexpr u32 kMsgSwapAlt = 31u;
inline constexpr u32 kMsgSwapMain = 32u;
inline constexpr u32 kMsgPromptAlt = 35u;
inline constexpr u32 kMsgPromptMain = 36u;
inline constexpr u32 kMsgPromptFollow = 37u;

inline constexpr u8 kSubPromptFollow = 3u;
inline constexpr u8 kSubPromptFinish = 4u;
inline constexpr u8 kSubSwapWaitConfirm = 3u;
inline constexpr u8 kSubSwapBranchA = 4u;
inline constexpr u8 kSubSwapBranchB = 5u;
inline constexpr u8 kSubSwapDone = 6u;
inline constexpr u8 kSubSwapAltStart = 15u;
inline constexpr u8 kSubSwapAltConfirm = 17u;
inline constexpr u8 kSubSwapAltCommit = 18u;

inline constexpr u8 kVarPromptBranch = 0x0Au;
inline constexpr u8 kVarPromptDone = 0x14u;
inline constexpr u8 kVarSwapDecline = 0x2Bu;
inline constexpr u8 kVarSwapAccept = 0x2Cu;
inline constexpr u8 kVarSwapDeclineAck = 0x2Du;
inline constexpr u8 kVarSwapDeclineDone = 0x2Eu;
inline constexpr u8 kVarSwapAcceptAck = 0x32u;
inline constexpr u8 kVarSwapCommitReady = 0x33u;
inline constexpr u8 kVar2SwapAlt = 5u;
inline constexpr u8 kVar2SwapMain = 6u;

inline constexpr u32 kFlagPromptDone = 0x1Au;
inline constexpr u32 kFlagSwapMomo = 0x16u;
inline constexpr u32 kFlagSwapPeco = 0x17u;
inline constexpr i32 kArenaOuterX = 0x270000;
inline constexpr i32 kArenaOuterY = 0xAD0000;

void StepPromptArenaEntry(Host& h) noexcept;

void SwapArenaConfirmBranch(Host& h, u8 target_step) noexcept;

void SwapArenaCommit(Host& h, u8 var2, u32 set_bit, u32 clear_bit) noexcept;

void StepSwapArenaAlt(Host& h) noexcept;

void StepSwapArenaSelect(Host& h) noexcept;

void StepSwapArenaMainFinish(Host& h) noexcept;

void StepSwapArenaPartner(Host& h) noexcept;

} // namespace bof3::story::arena_entry
