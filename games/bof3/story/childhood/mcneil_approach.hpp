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

inline void FinishBranch(Host& h, u32 flag_bit, bool clear_var0, bool clear_var3) noexcept {
    if (clear_var0) {
        h.vars->bytes[0] = 0u;
    }
    h.vars->bytes[1] = 0u;
    h.vars->bytes[2] = 0u;
    if (clear_var3) {
        h.vars->bytes[3] = 0u;
    }
    h.clear_script(h.user);
    ReturnToStart(h);
    h.set_flag(h.user, flag_bit);
}

inline void StepMcneilOpening(Host& h, const McneilOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[2] = 1u;
        h.set_script(h.user);
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneil), TileCoord(kMcneilTileX), TileCoord(kMcneilTileY),
                      kAreaEntryLoad);
        h.set_prev_selection(h.user, 1u);
        break;
    case 1u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        ops.step_camera_offset_z(h.user, kCamStepOffsetZ, 0, false);
        if (++h.vars->bytes[3] == kCamPanTicks) {
            ops.step_camera_offset_z(h.user, 0, 0, true);
            h.vars->bytes[3] = 0u;
            h.vars->bytes[1] = 0u;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarMcneilCue6) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = kSubMcneilStopSeq;
        }
        break;
    case kSubMcneilStopSeq:
        if (h.vars->bytes[0] == kVarMcneilCue13) {
            h.seq_stop(h.user, 0, 1);
            h.cursor->sub_step = kSubMcneilPlayBgm;
        }
        break;
    case kSubMcneilPlayBgm:
        if (h.vars->bytes[0] == kVarMcneilCue1E) {
            h.bgm_play(h.user, 0, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = kSubMcneilWarpOut;
        }
        break;
    case kSubMcneilWarpOut:
        if (h.vars->bytes[0] == kVarMcneilCue28) {
            h.set_script(h.user);
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 2u;
            h.cursor->sub_step = kSubMcneilFinish;
            h.set_flag(h.user, kFlagMcneilWarp);
            h.area_change(h.user, static_cast<i32>(kAreaMcneil), TileCoord(kMcneilTileX), TileCoord(kMcneilTileY),
                          kAreaEntryLoad | kFacingUp);
        }
        break;
    case kSubMcneilFinish:
        if (h.vars->bytes[0] == kVarMcneilCue4) {
            FinishBranch(h, kFlagMcneilDone, false, true);
        }
        break;
    default:
        break;
    }
}

inline void StepConfirmBranch(Host& h, bool clear_var0, bool clear_var3_on_19) noexcept {
    if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
        return;
    }
    if (h.vars->bytes[3] == kVar3ConfirmA) {
        FinishBranch(h, kFlagMcneilBranchA, clear_var0, true);
    } else if (h.vars->bytes[3] == kVar3ConfirmB) {
        FinishBranch(h, kFlagMcneilBranchB, clear_var0, clear_var3_on_19);
    }
}

inline void StepMcneilDialogs(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubMcneilDlgA:
    case kSubMcneilDlgB:
        if (h.game_request(h.user) != kRequestMessage) {
            WaitMessage(h, kMsgMcneil, static_cast<u8>(h.cursor->sub_step + 1u));
        }
        break;
    case kSubMcneilDlgAWait:
    case kSubMcneilDlgBWait:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        }
        break;
    case kSubMcneilDlgAConfirm:
        StepConfirmBranch(h, false, true);
        break;
    case kSubMcneilDlgBConfirm:
        StepConfirmBranch(h, true, true);
        break;
    default:
        break;
    }
}

inline void StepMcneilBranches(Host& h, const McneilOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubMcneilDlgA) {
        StepMcneilDialogs(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubMcneilSeedA:
        if (h.vars->bytes[0] == kVarMcneilCue0B) {
            ops.seed_lead_actor(h.user, kScriptLeadA);
            h.cursor->sub_step = kSubMcneilSeedB;
            h.vars->bytes[0] = kVarMcneilCue0C;
            h.setup_party(h.user, 2);
        }
        break;
    case kSubMcneilSeedB:
        if (h.vars->bytes[0] == kVarMcneilCue0D) {
            ops.seed_lead_actor(h.user, kScriptLeadB);
            h.cursor->sub_step = kSubMcneilBranch;
            h.vars->bytes[0] = kVarMcneilCue0E;
        }
        break;
    case kSubMcneilBranch:
        if (h.vars->bytes[3] == kVar3ConfirmA) {
            FinishBranch(h, kFlagMcneilBranchA, false, true);
        } else if (h.vars->bytes[3] == kVar3ConfirmB) {
            FinishBranch(h, kFlagMcneilBranchB, false, true);
        }
        break;
    default:
        break;
    }
}

inline void StepMcneil(Host& h, const McneilOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubMcneilFinish) {
        StepMcneilOpening(h, ops);
    } else {
        StepMcneilBranches(h, ops);
    }
}

} // namespace bof3::story::mcneil_approach
