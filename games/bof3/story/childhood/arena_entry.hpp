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

inline void StepPromptArenaEntry(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u: {
        if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
            break;
        }
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u) {
            h.start_message(h.user, kMsgPromptAlt);
        } else if (idx == 2u) {
            h.start_message(h.user, kMsgPromptMain);
        } else {
            return;
        }
        h.set_game_request(h.user, kRequestMessage);
        h.cursor->sub_step = 1u;
        break;
    }
    case 1u:
        if (h.vars->bytes[0] == 2u) {
            if (h.game_request(h.user) != kRequestMessage) {
                h.cursor->sub_step = 2u;
            }
            break;
        }
        if (h.vars->bytes[0] == kVarPromptBranch) {
            h.cursor->sub_step = kSubPromptFinish;
        }
        break;
    case 2u:
        WaitMessage(h, kMsgPromptFollow, kSubPromptFollow);
        break;
    case kSubPromptFollow:
        if (h.game_request(h.user) != kRequestMessage) {
            FinishScriptAndReset(h, true);
        }
        break;
    case kSubPromptFinish:
        if (h.vars->bytes[0] == kVarPromptDone) {
            h.set_flag(h.user, kFlagPromptDone);
            FinishScriptAndReset(h, true);
        }
        break;
    default:
        break;
    }
}

inline void SwapArenaConfirmBranch(Host& h, u8 target_step) noexcept {
    if (h.game_request(h.user) == kRequestMessage) {
        return;
    }
    if (h.vars->bytes[0] == kVarSwapDecline) {
        h.vars->bytes[0] = kVarSwapDeclineAck;
        h.cursor->sub_step = kSubSwapBranchA;
    } else if (h.vars->bytes[0] == kVarSwapAccept) {
        h.vars->bytes[0] = kVarSwapAcceptAck;
        h.cursor->sub_step = target_step;
    }
}

inline void SwapArenaCommit(Host& h, u8 var2, u32 set_bit, u32 clear_bit) noexcept {
    if (h.vars->bytes[0] != kVarSwapCommitReady || h.game_request(h.user) == kRequestMessage) {
        return;
    }
    h.vars->bytes[2] = var2;
    h.cursor->sub_step = kSubSwapDone;
    h.set_flag(h.user, set_bit);
    h.clear_flag(h.user, clear_bit);
    h.area_change(h.user, static_cast<i32>(kAreaContestOuter), kArenaOuterX, kArenaOuterY, kFacingRight);
}

inline void StepSwapArenaAlt(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubSwapAltStart:
        if ((h.message_flags(h.user) & kFrontendConfirm) != 0u) {
            WaitMessage(h, kMsgSwapAlt, kSubSwapAltConfirm);
        }
        break;
    case kSubSwapAltConfirm:
        SwapArenaConfirmBranch(h, kSubSwapAltCommit);
        break;
    case kSubSwapAltCommit:
        SwapArenaCommit(h, kVar2SwapAlt, kFlagSwapMomo, kFlagSwapPeco);
        break;
    default:
        break;
    }
}

inline void StepSwapArenaSelect(Host& h) noexcept {
    if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
        return;
    }
    const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
    if (idx == 1u) {
        h.cursor->sub_step = kSubSwapAltStart;
    } else if (idx == 2u) {
        h.cursor->sub_step = 1u;
    }
}

inline void StepSwapArenaMainFinish(Host& h) noexcept {
    if (h.cursor->sub_step == kSubSwapBranchA) {
        if (h.vars->bytes[0] == kVarSwapDeclineDone && h.game_request(h.user) != kRequestMessage) {
            FinishScriptAndReset(h, true);
        }
    } else if (h.cursor->sub_step == kSubSwapBranchB) {
        SwapArenaCommit(h, kVar2SwapMain, kFlagSwapPeco, kFlagSwapMomo);
    } else if (h.cursor->sub_step == kSubSwapDone && h.vars->bytes[0] == 2u) {
        h.vars->ClearExceptChoice();
        h.clear_script(h.user);
        ReturnToStart(h);
    }
}

inline void StepSwapArenaPartner(Host& h) noexcept {
    if (h.cursor->sub_step >= kSubSwapAltStart) {
        StepSwapArenaAlt(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        StepSwapArenaSelect(h);
        break;
    case 1u:
        if ((h.message_flags(h.user) & kFrontendConfirm) != 0u) {
            WaitMessage(h, kMsgSwapMain, 2u);
        }
        break;
    case 2u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = kSubSwapWaitConfirm;
        }
        break;
    case kSubSwapWaitConfirm:
        SwapArenaConfirmBranch(h, kSubSwapBranchB);
        break;
    case kSubSwapBranchA:
    case kSubSwapBranchB:
    case kSubSwapDone:
        StepSwapArenaMainFinish(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::arena_entry
