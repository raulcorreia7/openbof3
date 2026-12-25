// [bof3:childhood.rules] Source: SCENA01..SCENA07 (emi/scenario/scena01..07 :: childhood scenario rules)
#include <bof3/story/childhood/arena_entry.hpp>
#include <bof3/story/childhood/bunyan_raid.hpp>
#include <bof3/story/childhood/cedar_woods_house.hpp>
#include <bof3/story/childhood/emitai_match.hpp>
#include <bof3/story/childhood/garr_match.hpp>
#include <bof3/story/childhood/manor_courtyard.hpp>
#include <bof3/story/childhood/manor_fights.hpp>
#include <bof3/story/childhood/manor_infiltration.hpp>
#include <bof3/story/childhood/manor_roof.hpp>
#include <bof3/story/childhood/mcneil_approach.hpp>
#include <bof3/story/childhood/rooftop_confrontation.hpp>
#include <bof3/story/childhood/wyndia_castle.hpp>
#include <bof3/story/childhood/wyndia_lower.hpp>

namespace bof3::story {
namespace {
constexpr usize kVarSlot3 = 3u;
} // namespace
} // namespace bof3::story

namespace bof3::story::arena_entry {

void StepPromptArenaEntry(Host& h) noexcept {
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

void SwapArenaConfirmBranch(Host& h, u8 target_step) noexcept {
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

void SwapArenaCommit(Host& h, u8 var2, u32 set_bit, u32 clear_bit) noexcept {
    if (h.vars->bytes[0] != kVarSwapCommitReady || h.game_request(h.user) == kRequestMessage) {
        return;
    }
    h.vars->bytes[2] = var2;
    h.cursor->sub_step = kSubSwapDone;
    h.set_flag(h.user, set_bit);
    h.clear_flag(h.user, clear_bit);
    h.area_change(h.user, static_cast<i32>(kAreaContestOuter), kArenaOuterX, kArenaOuterY, kFacingRight);
}

void StepSwapArenaAlt(Host& h) noexcept {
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

void StepSwapArenaSelect(Host& h) noexcept {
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

void StepSwapArenaMainFinish(Host& h) noexcept {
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

void StepSwapArenaPartner(Host& h) noexcept {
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

namespace bof3::story::bunyan_raid {

void SpawnRaidPair(Host& h, const RaidOps& ops) noexcept {
    h.bgm_play(h.user, kBgmRaidStart, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
    ops.spawn_typed(h.user, kActorRaidA);
    ops.spawn_typed(h.user, kActorRaidB);
}

void StepRaidFadeIn(Host& h) noexcept {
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

void StepRaidEarly(Host& h, const RaidOps& ops) noexcept {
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
        h.vars->bytes[kVarSlot3] = 0u;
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

void StepRaidAction(Host& h, const RaidOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubActionInput:
        if ((h.vars->bytes[kVarSlot3] & kVarActionMask) != 0u) {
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

void StepBunyanRaid(Host& h, const RaidOps& ops) noexcept {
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

namespace bof3::story::cedar_woods_house {

namespace {
constexpr u8 kVarShopOpen = 0xC8u;
constexpr u8 kVarShopClose = 0xC9u;
constexpr u8 kVarCutsceneStart = 0x64u;
constexpr u8 kVarCutsceneSkip = 0x65u;
constexpr u8 kSubShopWait = 3u;
constexpr u8 kSubShopAltPrompt = 7u;
constexpr u8 kSubShopAltWait = 8u;
constexpr u8 kSubCutsceneFade = 0x14u;
constexpr u8 kSubCutsceneXaStart = 0x15u;
constexpr u8 kSubCutsceneXaWait = 0x16u;
constexpr u8 kSubCutsceneWarp = 0x17u;
constexpr u8 kSubCutsceneEnd = 0x18u;
constexpr i32 kSeqFadeRate = 4;
constexpr i32 kSeqFadeTicks = 0x1E;
constexpr u8 kVar2CutsceneWarp = 5u;
constexpr i32 kBgmCedarWoodsHouse = 7;
} // namespace

void HandleShopPrompt(Host& h, const ShopOps& ops) noexcept {
    if (h.game_request(h.user) == kRequestMessage) {
        return;
    }
    if (h.vars->bytes[0] == kVarShopOpen) {
        ops.open_shop(h.user);
        h.cursor->sub_step = kSubShopWait;
    } else if (h.vars->bytes[0] == kVarShopClose) {
        FinishScriptAndReset(h, true);
    }
}

void StepCedarWoodsCutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == kVarCutsceneStart) {
            h.vars->bytes[0] = 0u;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = kSubCutsceneFade;
        }
        if (h.vars->bytes[0] == kVarCutsceneSkip) {
            FinishScriptAndReset(h, true);
        }
        break;
    case kSubCutsceneFade:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.rebuild_party(h.user);
            h.cursor->sub_step = kSubCutsceneXaStart;
            h.seq_fade_out(h.user, 0, 0, kSeqFadeRate, kSeqFadeTicks);
        }
        break;
    case kSubCutsceneXaStart:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = kSubCutsceneXaWait;
        break;
    case kSubCutsceneXaWait:
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = kSubCutsceneWarp;
        }
        break;
    case kSubCutsceneWarp: {
        h.vars->bytes[2] = kVar2CutsceneWarp;
        h.cursor->sub_step = kSubCutsceneEnd;
        const bool three = h.party_size(h.user) == 3u;
        const i32 x = three ? TileCoord(0x51) : TileCoord(0x50);
        const i32 y = three ? TileCoord(8) : TileCoord(5);
        const i32 entry = kAreaEntryLoad | (three ? kFacingDown : kFacingDownLeft);
        h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsHouse), x, y, entry);
        h.bgm_play(h.user, kBgmCedarWoodsHouse, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        break;
    }
    default:
        break;
    }
}

void StepCedarWoodsHouse(Host& h, const ShopOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 1u:
    case kSubCutsceneEnd:
        if (h.vars->bytes[0] == 1u) {
            FinishScriptAndReset(h, false);
        }
        break;
    case 2u:
    case kSubShopAltPrompt:
        HandleShopPrompt(h, ops);
        break;
    case kSubShopWait:
    case kSubShopAltWait:
        if (h.game_request(h.user) == kRequestIdle) {
            FinishScriptAndReset(h, true);
        }
        break;
    default:
        StepCedarWoodsCutscene(h);
        break;
    }
}

} // namespace bof3::story::cedar_woods_house

namespace bof3::story::emitai_match {

void ChangeEmitaiFacing(Host& h, i32 x_tile, i32 y_tile, i32 base_flags, i32 facing1, i32 facing2, bool clear_prev,
                        u8 prev_val) noexcept {
    const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
    if (idx != 1u && idx != 2u) {
        return;
    }
    h.area_change(h.user, static_cast<i32>(kAreaContestEmitaiFight), TileCoord(x_tile), TileCoord(y_tile),
                  base_flags | (idx == 1u ? facing1 : facing2));
    if (clear_prev) {
        h.set_prev_selection(h.user, prev_val);
    }
}

void StepEmitaiIntro(Host& h, const EmitaiOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
            break;
        }
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            WaitMessage(h, kMsgEmitaiAlt, 1u);
        } else {
            h.vars->bytes[0] = 0u;
            WaitMessage(h, kMsgEmitaiMain, kSubConfirmMain);
        }
        break;
    case 1u:
        if (h.game_request(h.user) != kRequestMessage) {
            WaitMessage(h, kMsgEmitaiMain, kSubConfirmMain);
        }
        break;
    case kSubConfirmMain:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = h.vars->bytes[0] == kVarAcceptMatch ? kSubBeginIntro : kSubCancel;
        }
        break;
    case kSubCancel:
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        ReturnToStart(h);
        break;
    case kSubBeginIntro:
        h.vars->bytes[0] = kVarCue5;
        h.cursor->sub_step = kSubWaitIntroWarp;
        break;
    case kSubWaitIntroWarp:
        if (h.vars->bytes[0] == kVarCue6) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubStartSweep;
            h.set_flag(h.user, kFlagEmitaiIntro);
            ChangeEmitaiFacing(h, kFaceTileX53, kFaceTileY7, kAreaEntryLoad, kFacingUp, 0, false);
        }
        break;
    case kSubStartSweep:
        h.seq_stop(h.user, 0, 0);
        h.play_se(h.user, AreaSe(kSeEmitaiCue));
        ops.init_voice16(h.user);
        h.cursor->sub_step = kSubSweepWaitCue1;
        break;
    default:
        break;
    }
}

void StepEmitaiSweep(Host& h, const EmitaiOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubSweepWaitCue1:
        if (h.vars->bytes[0] == 1u) {
            h.cursor->sub_step = kSubSweepWaitCue5;
        }
        break;
    case kSubSweepWaitCue5:
        if (h.vars->bytes[0] == kVarCue5) {
            h.cursor->sub_step = kSubSweepLoop;
            h.cursor->timer = 0u;
        }
        break;
    case kSubSweepLoop:
        if (++h.cursor->timer >= kSweepTimeoutTicks) {
            h.play_se(h.user, AreaSe(kSeEmitaiSweepEnd));
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubSweepBgm;
        }
        ops.sweep_voice16(h.user);
        if (ops.voice16_target(h.user) < kVoiceSweepTargetMin) {
            h.play_se(h.user, AreaSe(kSeEmitaiSweepEnd));
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubSweepBgm;
        }
        break;
    case kSubSweepBgm:
        if (h.vars->bytes[0] == kVarCue6) {
            h.bgm_play(h.user, kBgmEmitaiFight, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = kSubSweepReface;
        }
        break;
    case kSubSweepReface:
        if (h.vars->bytes[0] == kVarCue15) {
            h.cursor->sub_step = kSubSweepEndSe;
            h.set_flag(h.user, kFlagEmitaiReface);
            ChangeEmitaiFacing(h, kFaceTileX53, kFaceTileY7, kAreaEntryLoad, kFacingRight, kFacingUpRight, true,
                               kSlotNone);
        }
        break;
    case kSubSweepEndSe:
        h.play_se(h.user, AreaSe(kSeEmitaiCue));
        h.cursor->sub_step = kSubMatchEnter;
        break;
    default:
        break;
    }
}

void StepEmitaiFinish(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFinishFace:
        if (h.vars->bytes[0] == kVarCue14) {
            h.cursor->sub_step = kSubFinishOuter;
            ChangeEmitaiFacing(h, kFaceTileX52, kFaceTileY9, kAreaEntryLoad | kAreaEntryAlt, kFacingUpRight, kFacingUp,
                               true, kPrevEmitaiFinish);
        }
        break;
    case kSubFinishOuter:
        if (h.vars->bytes[0] == kVarCue21) {
            h.cursor->sub_step = kSubFinishScroll;
            h.area_change(h.user, static_cast<i32>(kAreaContestOuter), TileCoord(kOuterTileX), TileCoord(kOuterTileY),
                          kOuterEntryFlags);
            h.set_prev_selection(h.user, kPrevEmitaiOuter);
        }
        break;
    case kSubFinishScroll:
        if (h.vars->bytes[0] == 1u) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = kSubFinishEndFace;
            h.set_flag(h.user, kFlagEmitaiScroll);
        }
        break;
    case kSubFinishEndFace:
        if (h.vars->bytes[0] == kVarCue10) {
            h.cursor->sub_step = kSubFinishClose;
            h.set_flag(h.user, kFlagEmitaiEndFace);
            ChangeEmitaiFacing(h, kFaceTileX52, kFaceTileY7, kAreaEntryLoad | kAreaEntryAlt, kFacingDownRight,
                               kFacingRight, false);
        }
        break;
    case kSubFinishClose:
        if (h.vars->bytes[0] == 1u) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepEmitaiMatchEnd(Host& h) noexcept {
    if (h.cursor->sub_step >= kSubFinishFace) {
        StepEmitaiFinish(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubMatchEnter:
        if (h.vars->bytes[0] == kVarCue17) {
            h.cursor->sub_step = kSubMatchArena;
            h.set_flag(h.user, kFlagEmitaiEnter);
            h.area_change(h.user, static_cast<i32>(kAreaContestEmitaiFight), TileCoord(kEnterTileX),
                          TileCoord(kEnterTileY), kAreaEntryLoad | kFacingDownRight);
            h.set_prev_selection(h.user, kSlotNone);
        }
        break;
    case kSubMatchArena:
        if (h.vars->bytes[0] == kVarCue16) {
            h.cursor->sub_step = kSubMatchBattle;
            h.vars->bytes[2] = 2u;
            ChangeEmitaiFacing(h, kArenaTileX, kArenaTileY, kAreaEntryLoad, kFacingDownLeft, kFacingDown, true,
                               kSlotNone);
        }
        break;
    case kSubMatchBattle:
        if (h.vars->bytes[0] == kVarCue6) {
            h.play_se(h.user, AreaSe(kSeEmitaiSweepEnd));
            h.battle_scripted(h.user, static_cast<i32>(kBattleContestEmitai));
            h.cursor->sub_step = kSubMatchWon;
        }
        break;
    case kSubMatchWon:
        if (h.vars->bytes[0] == kVarCue10) {
            h.set_flag(h.user, kFlagEmitaiCleared);
            h.cursor->sub_step = kSubFinishFace;
            const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
            if (idx == 1u || idx == 2u) {
                h.setup_party(h.user, idx == 1u ? kPartyPresetAlt : kPartyPresetMain);
            }
        }
        break;
    default:
        break;
    }
}

void StepEmitaiFight(Host& h, const EmitaiOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubStartSweep) {
        StepEmitaiIntro(h, ops);
    } else if (h.cursor->sub_step <= kSubSweepEndSe) {
        StepEmitaiSweep(h, ops);
    } else {
        StepEmitaiMatchEnd(h);
    }
}

} // namespace bof3::story::emitai_match

namespace bof3::story::garr_match {

void StepGarrEarlyConfirm(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
            break;
        }
        if (h.vars->bytes[0] == 1u) {
            h.cursor->sub_step = 1u;
        } else {
            h.clear_script(h.user);
            h.vars->bytes[0] = 0u;
            ReturnToStart(h);
        }
        break;
    case 1u:
        h.vars->bytes[0] = 2u;
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarGarrCue3) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubGarrEnter;
            h.set_flag(h.user, kFlagGarrIntro);
            h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrIntroTileX),
                          TileCoord(kGarrIntroTileY), kAreaEntryLoad | kAreaEntryAlt | kFacingDownLeft);
            h.set_prev_selection(h.user, kPrevGarrEnter);
        }
        break;
    default:
        break;
    }
}

void StepGarrEarly(Host& h) noexcept {
    if (h.cursor->sub_step <= 2u) {
        StepGarrEarlyConfirm(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubGarrEnter:
        if (h.vars->bytes[0] == kVarGarrCue7) {
            h.cursor->sub_step = kSubGarrFadeOut;
            h.set_flag(h.user, kFlagGarrEnter);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.play_se(h.user, AreaSe(kSeGarrCue));
            const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
            if (idx == 1u || idx == 2u) {
                const i32 entry = kAreaEntryLoad | (idx == 1u ? kFacingDown : kFacingDownRight);
                h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrHallTileX),
                              TileCoord(kGarrHallTileY), entry);
                h.set_prev_selection(h.user, kSlotNone);
            }
        }
        break;
    case kSubGarrFadeOut:
        if (h.vars->bytes[0] == 2u) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = kSubGarrWaitFade;
        }
        break;
    case kSubGarrWaitFade:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubGarrArenaWarp;
        }
        break;
    default:
        break;
    }
}

void StepGarrMid(Host& h, const GarrOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGarrArenaWarp: {
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u) {
            h.scenario_dispatch(h.user, 0);
        } else if (idx == 2u) {
            h.scenario_dispatch(h.user, 1);
            h.scenario_dispatch(h.user, kScenarioGarrAlt);
        }
        h.vars->bytes[2] = 1u;
        h.cursor->sub_step = kSubGarrShowArena;
        h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrArenaTileX),
                      TileCoord(kGarrArenaTileY) + kCoordHalf, kAreaEntryLoad | kFacingUpRight);
        h.set_prev_selection(h.user, kSlotNone);
        break;
    }
    case kSubGarrShowArena:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubGarrScroll;
        break;
    case kSubGarrScroll:
        if (h.vars->bytes[0] == 1u) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = kSubGarrMusic;
        }
        break;
    case kSubGarrMusic:
        if (h.vars->bytes[0] == kVarGarrCue7) {
            h.play_se(h.user, AreaSe(kSeGarrBattle));
            h.bgm_play(h.user, kBgmGarrBattle, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = kSubGarrBattle;
        }
        break;
    case kSubGarrBattle:
        if (h.vars->bytes[0] == kVarGarrCue11) {
            h.battle_encounter(h.user, ops.lead_pos_x(h.user), ops.lead_pos_y(h.user), kEncounterGarr);
            h.battle_scripted(h.user, static_cast<i32>(kBattleContestGarr));
            h.cursor->sub_step = kSubGarrPostBattle;
        }
        break;
    default:
        break;
    }
}

void StepGarrLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubGarrPostBattle:
        if (h.vars->bytes[0] == kVarGarrCue12) {
            h.setup_party(h.user, kPartyPresetGarrPost);
            h.bgm_play(h.user, kBgmGarrOutro, static_cast<i32>(kBgmCueLevel), kBgmGarrOutroShape);
            h.cursor->sub_step = kSubGarrOutroFade;
        }
        break;
    case kSubGarrOutroFade:
        if (h.vars->bytes[0] == kVarGarrCue20) {
            h.cursor->sub_step = kSubGarrOutroBlackout;
            h.set_flag(h.user, kFlagGarrDefeated);
            h.set_ui_mode(h.user, kUiLongFadeOut);
        }
        break;
    case kSubGarrOutroBlackout:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubGarrOutroWarp;
        }
        break;
    case kSubGarrOutroWarp: {
        const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
        if (idx == 1u || idx == 2u) {
            h.cursor->sub_step = kSubGarrOutroShow;
            h.run_scenario(h.user, 1);
            h.run_scenario(h.user, idx == 1u ? 2 : kScenarioGarrAlt);
            const i32 entry = idx == 1u ? (kAreaEntryLoad | kFacingUp) : kAreaEntryLoad;
            h.area_change(h.user, static_cast<i32>(kAreaContestGarrFight), TileCoord(kGarrHallTileX),
                          TileCoord(kGarrOutroTileY), entry);
        }
        break;
    }
    case kSubGarrOutroShow:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubGarrOutroFinish;
        break;
    case kSubGarrOutroFinish:
        if (h.vars->bytes[0] == kVarGarrCue8) {
            h.rebuild_party(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.set_flag(h.user, kFlagGarrCleared);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepGarrMatch(Host& h, const GarrOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubGarrWaitFade) {
        StepGarrEarly(h);
    } else if (h.cursor->sub_step <= kSubGarrBattle) {
        StepGarrMid(h, ops);
    } else {
        StepGarrLate(h);
    }
}

void ShowGarrPrompt(Host& h) noexcept {
    ShowWarningStep(h, kMsgGarrPrompt, 0);
}

} // namespace bof3::story::garr_match

namespace bof3::story::manor_courtyard {

void CompleteCourtyardGate(Host& h, u16 flag_xor, bool set_request_type) noexcept {
    h.clear_script(h.user);
    h.vars->bytes[1] = 0u;
    h.vars->bytes[2] = 0u;
    ReturnToStart(h);
    h.set_flag(h.user, kFlagCourtyardOpen);
    h.set_flag(h.user, kFlagGateCleared);
    h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ flag_xor));
    h.area_change(h.user, static_cast<i32>(kAreaMcneilManorCourtyard), TileCoord(kCourtyardTileX),
                  TileCoord(kCourtyardTileY), kAreaEntryLoad | kFacingDown);
    if (set_request_type) {
        h.set_request_type(h.user, 1u);
    }
}

void StepApproachCutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubCutChoice:
        if (h.game_request(h.user) == kRequestMessage) {
            break;
        }
        if (h.vars->bytes[0] == kVarCutProceed) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubCutXaStart;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.rebuild_party(h.user);
            h.seq_fade_out(h.user, 0, 1, kSeqFadeLevel, kSeqFadeTicks);
        } else if (h.vars->bytes[0] == kVarCutCancel) {
            h.clear_script(h.user);
            h.vars->bytes[0] = 0u;
            ReturnToStart(h);
        }
        break;
    case kSubCutXaStart:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = kSubCutWaitXa;
        break;
    case kSubCutWaitXa:
        if (h.window_busy(h.user) != 0u) {
            break;
        }
        h.set_area_draw_flags(h.user, 0u);
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = kSubCutFadeIn;
        }
        break;
    case kSubCutFadeIn:
        h.set_ui_mode(h.user, kUiLongFadeIn);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubCutMsg;
        break;
    case kSubCutMsg:
        if (h.window_busy(h.user) == 0u) {
            h.bgm_play(h.user, kBgmApproach, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            WaitMessage(h, kMsgApproach, kSubCutDone);
        }
        break;
    case kSubCutDone:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepManorApproach(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileCoord(kApproachTileX),
                      TileCoord(kApproachTileY), kAreaEntryLoad);
        break;
    case 1u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarApproachReady) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagApproachMask));
            h.clear_script(h.user);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.set_flag(h.user, kFlagApproachDone);
        }
        break;
    case kSubGatePartyA:
    case kSubGatePartyB:
        h.setup_party(h.user, h.cursor->sub_step == kSubGatePartyA ? 1 : 2);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case kSubGateWaitA:
    case kSubGateWaitB:
        if (h.vars->bytes[0] == kVarGateReady) {
            CompleteCourtyardGate(h, kGameFlagGateXor, false);
        }
        break;
    case kSubGateAltWarp:
        if (h.vars->bytes[0] == kVarAltWarpReady) {
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagAltXor));
            const i32 entry =
                h.party_size(h.user) == kFullPartySize ? (kAreaEntryLoad | kFacingDown) : kAltEntryFallback;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorCourtyard), TileCoord(kCourtyardTileX),
                          TileCoord(kCourtyardTileY), entry);
        }
        break;
    default:
        StepApproachCutscene(h);
        break;
    }
}

void StepWallInfiltration(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileCoord(kWallTileX), TileCoord(kWallTileY),
                      kAreaEntryLoad);
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarApproachReady) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagApproachMask));
            h.clear_script(h.user);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.set_flag(h.user, kFlagApproachDone);
        }
        break;
    case kSubGatePartyA:
    case kSubGatePartyB:
        h.setup_party(h.user, h.cursor->sub_step == kSubGatePartyA ? 1 : 2);
        h.cursor->sub_step = static_cast<u8>(h.cursor->sub_step + 1u);
        break;
    case kSubGateWaitA:
    case kSubGateWaitB:
        if (h.vars->bytes[0] == kVarGateReady) {
            CompleteCourtyardGate(h, kGameFlagAltXor, true);
        }
        break;
    default:
        break;
    }
}

void ShowBoundaryWarning(Host& h) noexcept {
    ShowWarningStep(h, kMsgBoundary, 0);
}

} // namespace bof3::story::manor_courtyard

namespace bof3::story::manor_fights {

void StepManorFight(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.setup_party(h.user, kManorPresetInit);
        h.start_scroll(h.user, 1);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarManorCue15) {
            h.setup_party(h.user, kManorPresetMid);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarManorCue1F) {
            h.battle_encounter(h.user, TileCoord(kManorEncounterX), TileCoord(kManorEncounterY), kEncounterKassen);
            h.battle_scripted(h.user, static_cast<i32>(kBattleKassen));
            h.cursor->sub_step = kSubFightStep3;
        }
        break;
    case kSubFightStep3:
        if (h.vars->bytes[0] == kVarManorCue20) {
            h.setup_party(h.user, kManorPresetEnd);
            h.cursor->sub_step = kSubFightStep4;
        }
        break;
    case kSubFightStep4:
        if (h.vars->bytes[0] == kVarManorCue25) {
            h.set_flag(h.user, kFlagKassenCleared);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            h.cursor->sub_step = 0u;
            h.cursor->step = 0;
        }
        break;
    default:
        break;
    }
}

bool SpawnGalleryCamera(Host& h, const GalleryOps& ops, i32 angle_x, i32 angle_z) noexcept {
    const u8 slot = h.find_free_spawned(h.user);
    if (slot == kSlotNone) {
        return false;
    }
    const SpawnCameraSpec spec{
        .angle_x = angle_x,
        .angle_y = ops.camera_angle_y(h.user),
        .angle_z = angle_z,
        .layer = kGalleryCamLayer,
    };
    h.spawn_camera_actor(h.user, slot, spec);
    return true;
}

void StepGalleryFight(Host& h, const GalleryOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, kGalleryPresetStart);
        h.start_scroll(h.user, 2);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarGalleryCue2B) {
            h.battle_encounter(h.user, TileCoord(kGalleryEncounterX), TileCoord(kGalleryEncounterY), kEncounterGaltel);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (SpawnGalleryCamera(h, ops, kGalleryCam1AngleX, kGalleryCam1AngleZ)) {
            h.cursor->sub_step = kSubFightStep3;
        }
        break;
    case kSubFightStep3:
        if (h.vars->bytes[0] == kVarGalleryCue2F) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleGaltel));
            h.cursor->sub_step = kSubFightStep4;
        }
        break;
    case kSubFightStep4:
        if (h.vars->bytes[0] == kVarGalleryCue30) {
            h.setup_party(h.user, kGalleryPresetEnd);
            h.cursor->sub_step = kSubFightStep5;
        }
        break;
    case kSubFightStep5:
        if (SpawnGalleryCamera(h, ops, kGalleryCam2AngleX, kAngle45)) {
            h.cursor->sub_step = kSubFightStep6;
        }
        break;
    case kSubFightStep6:
        if (h.vars->bytes[0] == kVarGalleryCue31) {
            h.set_flag(h.user, kFlagGigoCleared);
            h.set_flag(h.user, kFlagGalleryCleared);
            FinishScriptAndReset(h, false);
        }
        break;
    default:
        break;
    }
}

void RequestUpperReturn(Host& h, i32 y_tile) noexcept {
    const i32 entry =
        kAreaEntryLoad | kAreaEntryAlt | (h.lead_char_id(h.user) == kCharRyuYoung ? kFacingUpRight : kFacingRight);
    const i32 x_tile = y_tile == kUpperReturnTileY26 ? kUpperReturnTileX59 : kUpperReturnTileX60;
    h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(x_tile), TileCoord(y_tile), entry);
}

void StepUpperFightLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubFightStep5:
        if (h.vars->bytes[0] == kVarUpperCue44) {
            h.setup_party(h.user, h.lead_char_id(h.user) == kCharRyuYoung ? kUpperPostPresetRyu : kUpperPostPresetAlt);
            h.cursor->sub_step = kSubFightStep6;
        }
        break;
    case kSubFightStep6:
        if (h.vars->bytes[0] == kVarUpperCue46) {
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = kSubFightStep7;
            RequestUpperReturn(h, kUpperReturnTileY26);
            h.set_prev_selection(h.user, kPrevUpperReturn);
        }
        break;
    case kSubFightStep7:
        h.start_scroll(h.user, kUpperExitScrollRoute);
        h.cursor->sub_step = kSubFightStep8;
        break;
    case kSubFightStep8:
        if (h.vars->bytes[0] == kVarUpperCue4B) {
            h.set_flag(h.user, kFlagUpperCleared);
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = kSubFightStep10;
            RequestUpperReturn(h, kUpperReturnTileY72);
        }
        break;
    case kSubFightStep10:
        h.clear_script(h.user);
        h.cursor->sub_step = 0u;
        h.cursor->step = 0;
        break;
    default:
        break;
    }
}

void StepUpperFight(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, h.lead_char_id(h.user) == kCharRyuYoung ? kUpperPresetRyu : kUpperPresetAlt);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarUpperCue3E) {
            h.start_scroll(h.user, kUpperScrollRoute);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarUpperCue41) {
            h.play_se(h.user, AreaSe(kSeUpperCue));
            h.cursor->sub_step = kSubFightStep3;
        }
        break;
    case kSubFightStep3:
        if (h.vars->bytes[0] == kVarUpperCue42) {
            h.set_flag(h.user, kFlagUpperIntro);
            h.battle_encounter(h.user, TileCoord(kUpperReturnTileX59), TileHalfCoord(kUpperReturnTileY72),
                               kEncounterDoksen);
            h.cursor->sub_step = kSubFightStep4;
        }
        break;
    case kSubFightStep4:
        if (h.vars->bytes[0] == kVarUpperCue43) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleDoksen));
            h.cursor->sub_step = kSubFightStep5;
        }
        break;
    default:
        StepUpperFightLate(h);
        break;
    }
}

} // namespace bof3::story::manor_fights

namespace bof3::story::manor_infiltration {

void ClearManorAreaFlags(Host& h) noexcept {
    h.clear_flag(h.user, kFlagManorResetBase);
    if (h.test_flag(h.user, kFlagManorResetGate) == 0u) {
        return;
    }
    for (u32 bit : kManorClearGroupA) {
        h.clear_flag(h.user, bit);
    }
    h.set_flag(h.user, kFlagManorResetSet);
    for (u32 bit : kManorClearGroupB) {
        h.clear_flag(h.user, bit);
    }
}

void StepManorCutsceneLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubCutEnd:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubCutLateStart:
        h.set_script(h.user);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.set_flag(h.user, kFlagCutLateStart);
        h.setup_party(h.user, kCutLatePreset);
        h.cursor->sub_step = kSubCutLateWarp;
        break;
    case kSubCutLateWarp:
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[2] = kVar2CutWarp;
            h.cursor->sub_step = kSubCutLateConfirm;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(kCutLateTileX),
                          TileCoord(kCutLateTileY), kCutLateEntry);
        }
        break;
    case kSubCutLateConfirm:
        if (h.vars->bytes[0] == kVarCutEnter && (h.message_flags(h.user) & kFrontendConfirm) != 0u) {
            h.seq_fade_out(h.user, 0, 0, kSeqFadeLevel, kSeqFadeTicks);
            h.rebuild_party(h.user);
            h.cursor->sub_step = 0u;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
        }
        if (h.vars->bytes[0] == kVarCutCancel) {
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
        }
        break;
    default:
        break;
    }
}

void StepManorCutsceneEntry(Host& h) noexcept {
    if (h.cursor->sub_step == 0u) {
        if (h.vars->bytes[0] == kVarCutEnter) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 2u;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 1u;
        }
        if (h.vars->bytes[0] == kVarCutCancel) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        return;
    }
    if (h.cursor->sub_step == kSubCutWarp) {
        i32 entry = kCutEntryOther;
        if (h.party_size(h.user) == kFullPartySize) {
            entry = kCutEntryFull;
        } else if (h.lead_char_id(h.user) == kCharRyuYoung) {
            entry = kCutEntryRyu;
        }
        h.cursor->sub_step = kSubCutEnd;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManor), TileCoord(kCutEntryTileX), TileCoord(kCutEntryTileY),
                      entry);
        h.bgm_play(h.user, kBgmCutscene, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
    }
}

void StepManorCutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
    case kSubCutWarp:
        StepManorCutsceneEntry(h);
        break;
    case 1u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.rebuild_party(h.user);
            h.cursor->sub_step = 2u;
            h.seq_fade_out(h.user, 0, 0, kSeqFadeLevel, kSeqFadeTicks);
        }
        break;
    case 2u:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = kSubCutXaWait;
        break;
    case kSubCutXaWait:
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = kSubCutWarp;
        }
        break;
    default:
        StepManorCutsceneLate(h);
        break;
    }
}

void StepCourtyardRetreat(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_script(h.user);
        WaitMessage(h, kMsgCourtyardRetreat, 1u);
        break;
    case 1u:
        if (h.game_request(h.user) != kRequestMessage) {
            if (h.vars->bytes[0] == kVarRetreatYes) {
                h.cursor->sub_step = 2u;
            }
            if (h.vars->bytes[0] == kVarRetreatNo) {
                h.cursor->sub_step = kSubRetreatAlt;
            }
        }
        break;
    case 2u:
        h.vars->bytes[0] = 0u;
        h.cursor->sub_step = kSubRetreatFinish;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), kRetreatX, kRetreatY, kRetreatEntry);
        h.set_prev_selection(h.user, kPrevManorArea);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagManorReturn));
        break;
    case kSubRetreatFinish:
        ClearManorAreaFlags(h);
        h.clear_script(h.user);
        ReturnToStart(h);
        break;
    case kSubRetreatAlt:
        FinishScriptAndReset(h, true);
        h.vars->bytes[1] = h.test_flag(h.user, kFlagRetreatAltVar) == 0u ? 0u : 1u;
        break;
    default:
        break;
    }
}

void StepGuardCapture(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[2] = kVar2CaptureInit;
        h.setup_party(h.user, kCapturePreset);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarCaptureReady) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgGuardCapture, kSubCaptureMsg);
        }
        break;
    case kSubCaptureMsg:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[2] = 0u;
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubCaptureFinish;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorArea), TileCoord(kCaptureTileX),
                          TileCoord(kCaptureTileY), kAreaEntryLoad | kFacingDownLeft);
            h.set_prev_selection(h.user, kPrevManorArea);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagManorReturn));
        }
        break;
    case kSubCaptureFinish:
        h.clear_script(h.user);
        ReturnToStart(h);
        ClearManorAreaFlags(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::manor_infiltration

namespace bof3::story::manor_infiltration {

void StepManorRoofTurn(Host& h, const RoofOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubRoofTurnRight:
        if (h.vars->bytes[0] == kVarRoofCue17 && ops.camera_turn_z(h.user, kRoofTurnTargetRight, 2) == 0) {
            h.cursor->sub_step = kSubRoofTurnPause;
            h.vars->bytes[kVarSlot3] = 0u;
        }
        break;
    case kSubRoofTurnPause:
        if (++h.vars->bytes[kVarSlot3] == kRoofTurnPauseTicks) {
            h.vars->bytes[kVarSlot3] = 0u;
            h.vars->bytes[0] = kVarRoofCue18;
            h.cursor->sub_step = kSubRoofTurnLeft;
        }
        break;
    case kSubRoofTurnLeft:
        if (h.vars->bytes[0] == kVarRoofCue18 && ops.camera_turn_z(h.user, kRoofTurnTargetLeft, -2) == 0) {
            h.cursor->sub_step = kSubRoofTurnWarp;
        }
        break;
    case kSubRoofTurnWarp:
        if (h.vars->bytes[0] == kVarRoofCue1A) {
            h.vars->bytes[2] = 2u;
            h.cursor->sub_step = kSubRoofTurnDone;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), TileCoord(kRoofTurnTileX),
                          TileCoord(kRoofTileY9), kAreaEntryLoad | kFacingDownRight);
        }
        break;
    case kSubRoofTurnDone:
        if (h.vars->bytes[0] == kVarRoofCue7) {
            h.vars->bytes[2] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepManorRoofClimb(Host& h, const RoofOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubRoofTurnRight) {
        StepManorRoofTurn(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubRoofClimbStart:
        if (ops.member1_field_mode(h.user) != kRoofWaitFieldMode) {
            h.setup_party(h.user, 2);
            h.cursor->sub_step = kSubRoofClimbWarp;
        }
        break;
    case kSubRoofClimbWarp:
        if (h.vars->bytes[0] == 2u) {
            h.vars->bytes[2] = 1u;
            h.run_scenario(h.user, 0);
            h.cursor->sub_step = kSubRoofClimbScroll;
            h.set_flag(h.user, 1u);
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), TileCoord(kRoofClimbTileX),
                          TileCoord(kRoofTileY7), kAreaEntryLoad | kFacingRight);
        }
        break;
    case kSubRoofClimbScroll:
        if (h.vars->bytes[0] == kVarRoofCue12) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = kSubRoofTurnRight;
        }
        break;
    default:
        break;
    }
}

void StepManorRoof(Host& h, const RoofOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[2] = 1u;
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), TileCoord(kRoofStartTileX),
                      TileCoord(kRoofTileY7), kAreaEntryLoad);
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarRoofCue6) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = kSubRoofScrollEnd;
        }
        break;
    case kSubRoofScrollEnd:
        if (h.vars->bytes[0] == kVarRoofCue7) {
            h.vars->bytes[2] = 1u;
            h.cursor->sub_step = kSubRoofFinish;
            h.area_change(h.user, static_cast<i32>(kAreaMcneilManorRoof), TileCoord(kRoofFinishTileX),
                          TileCoord(kRoofTileY9), kAreaEntryLoad | kFacingUp);
        }
        break;
    case kSubRoofFinish:
        if (h.vars->bytes[0] == kVarRoofCue9) {
            h.set_flag(h.user, kFlagRoofReached);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        StepManorRoofClimb(h, ops);
        break;
    }
}

} // namespace bof3::story::manor_infiltration

namespace bof3::story::mcneil_approach {

void FinishBranch(Host& h, u32 flag_bit, bool clear_var0, bool clear_var3) noexcept {
    if (clear_var0) {
        h.vars->bytes[0] = 0u;
    }
    h.vars->bytes[1] = 0u;
    h.vars->bytes[2] = 0u;
    if (clear_var3) {
        h.vars->bytes[kVarSlot3] = 0u;
    }
    h.clear_script(h.user);
    ReturnToStart(h);
    h.set_flag(h.user, flag_bit);
}

void StepMcneilOpening(Host& h, const McneilOps& ops) noexcept {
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
        if (++h.vars->bytes[kVarSlot3] == kCamPanTicks) {
            ops.step_camera_offset_z(h.user, 0, 0, true);
            h.vars->bytes[kVarSlot3] = 0u;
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

void StepConfirmBranch(Host& h, bool clear_var0, bool clear_var3_on_19) noexcept {
    if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
        return;
    }
    if (h.vars->bytes[kVarSlot3] == kVar3ConfirmA) {
        FinishBranch(h, kFlagMcneilBranchA, clear_var0, true);
    } else if (h.vars->bytes[kVarSlot3] == kVar3ConfirmB) {
        FinishBranch(h, kFlagMcneilBranchB, clear_var0, clear_var3_on_19);
    }
}

void StepMcneilDialogs(Host& h) noexcept {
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

void StepMcneilBranches(Host& h, const McneilOps& ops) noexcept {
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
        if (h.vars->bytes[kVarSlot3] == kVar3ConfirmA) {
            FinishBranch(h, kFlagMcneilBranchA, false, true);
        } else if (h.vars->bytes[kVarSlot3] == kVar3ConfirmB) {
            FinishBranch(h, kFlagMcneilBranchB, false, true);
        }
        break;
    default:
        break;
    }
}

void StepMcneil(Host& h, const McneilOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubMcneilFinish) {
        StepMcneilOpening(h, ops);
    } else {
        StepMcneilBranches(h, ops);
    }
}

} // namespace bof3::story::mcneil_approach

namespace bof3::story::rooftop_confrontation {

void StepEscapeSequence(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubEscapeStart:
        if (h.vars->bytes[0] == kVarEscapeCue12) {
            h.vars->bytes[2] = kVar2EscapeMount;
            h.cursor->sub_step = kSubEscapeWarp;
            h.cursor->flags = static_cast<u8>(h.cursor->flags | 1u);
            h.set_flag(h.user, kFlagEscapeStarted);
            h.area_change(h.user, static_cast<i32>(kAreaMountGlaus), TileCoord(kMountWarpTileX),
                          TileCoord(kMountWarpTileY), kAreaEntryLoad | kFacingLeft);
        }
        break;
    case kSubEscapeWarp:
        if (h.vars->bytes[0] == kVarEscapeCue14) {
            h.vars->bytes[2] = kVar2EscapeCliff;
            h.cursor->sub_step = kSubEscapeXa;
            h.area_change(h.user, static_cast<i32>(kAreaMountGlaus), TileCoord(kCliffWarpTileX),
                          TileCoord(kCliffWarpTileY), kCliffEntryFlags);
        }
        break;
    case kSubEscapeXa:
        h.cursor->timer = kEscapeDelayTicks;
        h.seq_stop(h.user, 0, 0);
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = kSubEscapeDelay;
        [[fallthrough]];
    case kSubEscapeDelay: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.play_se(h.user, AreaSe(kSeEscapeLanding));
            WaitMessage(h, kMsgEscape, kSubEscapeFadeIn);
        }
        break;
    }
    case kSubEscapeFadeIn:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_ui_mode(h.user, kUiLongFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubEscapeBgm;
        }
        break;
    case kSubEscapeBgm:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = kVarRoofCue6;
            h.cursor->sub_step = kSubEscapeDone;
            h.rebuild_party(h.user);
            h.bgm_play(h.user, kBgmEscape, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagEscape));
        }
        break;
    case kSubEscapeDone:
        if (h.vars->bytes[0] == kVarEscapeCue0B) {
            h.clear_script(h.user);
            h.vars->bytes[2] = kVar2EscapeEnd;
            h.vars->bytes[kVarSlot3] = 0u;
            h.cursor->sub_step = 0u;
            h.cursor->step = kStepPostEscape;
        }
        break;
    default:
        break;
    }
}

void StepNueBattle(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubNueScroll:
        if (h.vars->bytes[0] == kVarNueCue1F) {
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = kSubNueEncounter;
        }
        break;
    case kSubNueEncounter:
        if (h.vars->bytes[0] == kVarNueCue20) {
            h.battle_encounter(h.user, TileCoord(kNueTileX), TileCoord(kNueTileY), 2);
            h.start_scroll(h.user, 2);
            h.cursor->sub_step = kSubNueScripted;
        }
        break;
    case kSubNueScripted:
        if (h.vars->bytes[0] == kVarNueCue23) {
            h.cursor->sub_step = kSubNueClearFlag;
            h.battle_scripted(h.user, static_cast<i32>(kBattleNueMountGlaus));
        }
        break;
    case kSubNueClearFlag:
        if (h.vars->bytes[0] == kVarNueCue24) {
            h.cursor->sub_step = kSubNueSignal;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagEscape));
        }
        break;
    case kSubNueSignal:
        h.cursor->sub_step = kSubNueFinish;
        h.vars->bytes[0] = kVarNueCue40;
        break;
    case kSubNueFinish:
        if (h.vars->bytes[0] == kVarNueCue40) {
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 0u;
            ReturnToStart(h);
            h.cursor->timer = 0u;
            h.clear_script(h.user);
            h.set_flag(h.user, kFlagNueCleared);
        }
        break;
    default:
        break;
    }
}

void StepRooftopWait(Host& h, const RooftopOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubRoofWaitFirst:
        if (++h.cursor->timer >= kRoofLongWaitTicks) {
            h.play_se(h.user, AreaSe(kSeRoofImpact));
            h.cursor->timer = 0u;
            h.vars->bytes[0] = kVarRoofCue8;
            h.cursor->sub_step = kSubRoofTurnBack;
        }
        break;
    case kSubRoofTurnBack:
        if (ops.camera_turn_x(h.user, kRoofCamTargetRight, 2) == 0) {
            h.cursor->sub_step = kSubRoofWaitSecond;
        }
        break;
    case kSubRoofWaitSecond:
        if (++h.cursor->timer >= kRoofShortWaitTicks) {
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubEscapeStart;
            h.vars->bytes[0] = kVarRoofCue15;
        }
        break;
    default:
        break;
    }
}

void StepRooftopOpening(Host& h, const RooftopOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubRoofWaitFirst) {
        StepRooftopWait(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u: {
        const i32 x = ops.lead_tile_x(h.user);
        const i32 y = ops.lead_tile_y(h.user);
        if ((x == kRoofTriggerMinX || x == kRoofTriggerMaxX) && y < kRoofTriggerMaxY) {
            h.set_script(h.user);
            h.cursor->timer = 0u;
            h.cursor->sub_step = 1u;
            h.vars->bytes[0] = 1u;
            h.vars->bytes[kVarSlot3] = 0u;
            ops.init_voice23(h.user);
            h.setup_party(h.user, kRoofPresetStart);
            h.start_scroll(h.user, 0);
            ops.set_scene_mode(h.user, 1u);
        }
        break;
    }
    case 1u:
        if (h.vars->bytes[0] == kVarRoofCue3 && ops.camera_turn_x(h.user, kRoofCamTargetLeft, -2) == 0) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (++h.cursor->timer >= kRoofShortWaitTicks) {
            h.vars->bytes[0] = kVarRoofCue5;
            h.cursor->timer = 0u;
            h.cursor->sub_step = kSubRoofWaitFirst;
            h.play_se(h.user, AreaSe(0u));
            ops.set_scene_mode(h.user, 2u);
        }
        break;
    default:
        break;
    }
}

void StepRooftopConfrontation(Host& h, const RooftopOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubRoofWaitSecond) {
        StepRooftopOpening(h, ops);
    } else if (h.cursor->sub_step >= kSubNueScroll) {
        StepNueBattle(h);
    } else {
        StepEscapeSequence(h);
    }
}

} // namespace bof3::story::rooftop_confrontation

namespace bof3::story::wyndia_castle {

void StepWyndiaCastle(Host& h, const CastleOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarCastleCue08) {
            h.cursor->sub_step = 2u;
            h.set_flag(h.user, kFlagCastleTemp);
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaCastle), TileCoord(kCastleHallTileX),
                          TileCoord(kCastleHallTileY), kAreaEntryLoad | kFacingUp);
        }
        break;
    case 2u:
        h.start_scroll(h.user, 1);
        h.set_flag(h.user, kFlagCastleCleared);
        h.cursor->sub_step = kSubCastleWarpBalcony;
        break;
    case kSubCastleWarpBalcony:
        if (h.vars->bytes[0] == kVarCastleCue11) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = kSubCastleWaitTimer;
            h.cursor->timer = kCastleWaitTicks;
            h.set_area_draw_flags(h.user, 0u);
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaCastle), TileHalfCoord(kCastleBalconyHalfX),
                          TileCoord(kCastleBalconyTileY), kAreaEntryLoad | kFacingUpRight);
        }
        break;
    case kSubCastleWaitTimer: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.set_ui_mode(h.user, kUiSlowFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubCastleFadeIn;
        }
        break;
    }
    case kSubCastleFadeIn:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = kSubCastleFinish;
        }
        break;
    case kSubCastleFinish:
        if (h.vars->bytes[0] == 2u && ops.camera_moving(h.user) == 0u) {
            h.clear_flag(h.user, kFlagCastleTemp);
            h.set_flag(h.user, kFlagCastleCleared);
            h.clear_script(h.user);
            h.vars->bytes[0] = 0u;
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::story::wyndia_castle

namespace bof3::story::wyndia_lower {

void StepWyndiaLowerLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubLowerCutWarp:
        if (h.cursor->timer != 0u) {
            h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
            break;
        }
        h.set_script(h.user);
        h.set_flag(h.user, kFlagLowerIntro);
        h.vars->bytes[0] = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaWyndiaLower), TileCoord(kLowerTileX), TileCoord(kLowerTileY),
                      kAreaEntryLoad | kFacingUpRight);
        h.cursor->sub_step = kSubLowerCutWait;
        break;
    case kSubLowerCutWait:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = kSubLowerFinish;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubLowerFinish:
        if (h.vars->bytes[0] == kVarLowerFinishCue) {
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case kSubLowerMsgDone:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = kSubLowerWaitMsgReq;
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kGameFlagLowerClear)));
        }
        break;
    default:
        break;
    }
}

void StepWyndiaLower(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.setup_party(h.user, 0);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarLowerFadeCue) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->timer = kLowerFadeTicks;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.start_message(h.user, kMsgWyndiaLower);
            h.set_game_request(h.user, kRequestMessage);
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubLowerWarp;
        }
        break;
    case kSubLowerWarp:
        if (h.game_request(h.user) != kRequestMessage) {
            h.area_change(h.user, static_cast<i32>(kAreaWyndiaLower), TileCoord(kLowerTileX), TileCoord(kLowerTileY),
                          kAreaEntryLoad | kFacingUp);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = kSubLowerWaitWarp;
        }
        break;
    case kSubLowerWaitWarp:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.clear_script(h.user);
            h.cursor->sub_step = kSubLowerWaitMsgReq;
        }
        break;
    case kSubLowerWaitMsgReq:
        if (h.game_request(h.user) == kRequestMessage && h.message_request(h.user) == kLowerMsgRequestCode) {
            h.cursor->sub_step = kSubLowerMsgDone;
        }
        break;
    default:
        StepWyndiaLowerLate(h);
        break;
    }
}

} // namespace bof3::story::wyndia_lower
