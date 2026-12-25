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

inline void SpawnRaidPair(Host& h, const RaidOps& ops) noexcept {
    h.bgm_play(h.user, kBgmRaidStart, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
    ops.spawn_typed(h.user, kActorRaidA);
    ops.spawn_typed(h.user, kActorRaidB);
}

inline void StepRaidFadeIn(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFadeStart:
        if (h.vars->bytes[0] == 2u) {
            h.bgm_play(h.user, kBgmRaidFade, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.set_area_draw_flags(h.user, 0u);
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = kSubFadeDraw;
        }
        break;
    case kSubFadeDraw:
        if (h.vars->bytes[0] == kVarFadeDraw) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubFadeExit;
        }
        break;
    case kSubFadeExit:
        if (h.vars->bytes[0] == kVarFadeExit) {
            h.cursor->sub_step = kSubWarpBunyan;
            h.set_ui_mode(h.user, kUiSlowFadeOut);
        }
        break;
    default:
        break;
    }
}

inline void StepRaidEarly(Host& h, const RaidOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubFadeStart) {
        StepRaidFadeIn(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.message_request(h.user) == 2u && (h.message_flags(h.user) & kFrontendConfirm) != 0u &&
            ops.chest_flag_4(h.user) != 0u) {
            h.set_script(h.user);
            h.vars->bytes[0] = kVarEarlyStart;
            h.cursor->sub_step = 1u;
            h.cursor->step = kStepEarlyStart;
        }
        break;
    case 1u:
        h.set_flag(h.user, kFlagRaidEarly);
        h.cursor->sub_step = 2u;
        h.setup_party(h.user, 2);
        h.vars->bytes[3] = 0u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarEarlyStop) {
            h.seq_stop(h.user, 0, 1);
            h.cursor->sub_step = kSubEarlyEnd;
        }
        break;
    case kSubEarlyEnd:
        if (h.vars->bytes[0] == kVarEarlyEnd) {
            ReturnToStart(h);
            h.vars->bytes[1] = kVarEarlyReset;
            h.vars->bytes[2] = kVarEarlyReset;
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
        }
        break;
    default:
        break;
    }
}

inline void StepRaidAction(Host& h, const RaidOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubActionInput:
        if ((h.vars->bytes[3] & kVarActionMask) != 0u) {
            h.cursor->sub_step = kSubActionBranch;
            ops.clear_member_flag(h.user, 0u, kMemberFlagBusy);
        } else if (h.vars->bytes[1] != 2u && ops.pad_pressed(h.user) == kPadRUp) {
            ops.set_member_flag(h.user, 0u, kMemberFlagBusy);
            h.play_se(h.user, AreaSe(kSeRaidStrike));
            ops.select_script(h.user, kScriptRaidStrike);
            h.vars->bytes[1] = 1u;
            h.cursor->sub_step = kSubActionAnim;
        }
        break;
    case kSubActionAnim:
        if (ops.member0_script_pc(h.user) == kAnimStrikePc && ops.member0_anim_delay(h.user) == 1u) {
            ops.select_script(h.user, kScriptRaidRecover);
            h.cursor->sub_step = kSubActionInput;
        }
        break;
    case kSubActionBranch:
        if ((h.vars->bytes[2] & kVarActionMask) != 0u) {
            h.vars->bytes[0] = kVarBranchDone;
            h.cursor->sub_step = kSubFinishScroll;
        } else {
            h.vars->bytes[0] = kVarBranchRespawn;
            h.cursor->sub_step = kSubActionRespawn;
        }
        break;
    case kSubActionRespawn:
        if (h.vars->bytes[0] == kVarRespawnCue) {
            h.vars->bytes[0] = kVarRespawnNext;
            h.vars->ClearExceptChoice();
            h.cursor->timer = 0u;
            SpawnRaidPair(h, ops);
            ops.set_member_flag(h.user, 0u, kMemberFlagBusy);
            ops.set_member_flag(h.user, 1u, kMemberFlagBusy);
            h.setup_party(h.user, kPartyPresetRespawn);
            h.cursor->sub_step = kSubActionInput;
        }
        break;
    default:
        break;
    }
}

inline void StepBunyanRaid(Host& h, const RaidOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubWarpBunyan:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = kSubWaitRaidMsg;
            h.vars->bytes[2] = kVar2WarpPreset;
            h.set_area_draw_flags(h.user, 0u);
            ops.clear_rei_joined(h.user);
            h.scenario_dispatch(h.user, 0);
            h.set_flag(h.user, kFlagRaidStart);
            h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsBunyan), TileCoord(kBunyanTileX),
                          TileCoord(kBunyanTileY), kAreaEntryLoad | kFacingDownRight);
        }
        break;
    case kSubWaitRaidMsg:
        if (h.game_request(h.user) != kRequestMessage && h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 2u;
            h.cursor->sub_step = kSubSpawnPair;
        }
        break;
    case kSubSpawnPair:
        if (h.vars->bytes[0] == kVarEarlyStart) {
            SpawnRaidPair(h, ops);
            h.cursor->sub_step = kSubActionInput;
        }
        break;
    case kSubFinishScroll:
        h.setup_party(h.user, kPartyPresetFinish);
        h.start_scroll(h.user, 2);
        h.cursor->sub_step = kSubFinishComplete;
        break;
    case kSubFinishComplete:
        if (h.vars->bytes[0] == kVarFinishCue && ops.camera_moving(h.user) == 0u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagRaidToggle));
            h.set_flag(h.user, kFlagRaidDone);
            h.clear_script(h.user);
            h.vars->ClearExceptChoice();
            h.cursor->timer = 0u;
            ReturnToStart(h);
        }
        break;
    default:
        if (h.cursor->sub_step <= kSubFadeExit) {
            StepRaidEarly(h, ops);
        } else {
            StepRaidAction(h, ops);
        }
        break;
    }
}

} // namespace bof3::story::bunyan_raid
