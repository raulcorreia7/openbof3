#include "scena12_sea_of_trees.hpp"

#include <array>

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

inline constexpr u16 kMarinerHutArea = 101u;
constexpr usize kVarSlot3 = 3u;
constexpr u8 kVar2BoostWin = 3u;
constexpr u32 kFlagBitMask = 63u;
constexpr u8 kCharFlagMinLow = 7u;
constexpr u8 kCharFlagMaxLow = 10u;
constexpr u32 kCharFlagBaseLow = 0x1Au;
constexpr u8 kCharFlagMinHigh = 13u;
constexpr u8 kCharFlagMaxHigh = 18u;
constexpr u32 kCharFlagBaseHigh = 0x1Eu;
constexpr u32 kCharFlagEnd = 0x23u;

constexpr u8 kSubBoardMsg = 10u;
constexpr u8 kSubBoardDone = 11u;
constexpr u8 kSubBoardPrompt = 20u;
constexpr u8 kSubBoardHut = 21u;
constexpr u8 kSubBoardFlash = 22u;
constexpr u8 kSubBoardPalette = 23u;
constexpr u8 kSubBoardAfterPal = 24u;
constexpr u8 kSubBoardFade = 25u;
constexpr u8 kSubBoardBlackout = 26u;
constexpr u8 kSubBoardShop = 27u;
constexpr u8 kSubBoardReturn = 28u;
constexpr u8 kSubBoardEndA = 29u;
constexpr u8 kSubBoardEndB = 39u;

constexpr u8 kSubBoostIntroDone = 3u;
constexpr u8 kSubBoostStart = 5u;
constexpr u8 kSubBoostWarp = 6u;
constexpr u8 kSubBoostScroll = 7u;
constexpr u8 kSubBoostReturn = 8u;
constexpr u8 kSubBoostFinish = 9u;
constexpr u8 kSubBoostCheck = 20u;
constexpr u8 kSubBoostFailWarp = 21u;
constexpr u8 kSubBoostFailDone = 22u;
constexpr u8 kSubBoostWarn = 27u;
constexpr u8 kSubBoostWarnDone = 28u;
constexpr u8 kSubBoostWinWarp = 40u;
constexpr u8 kSubBoostWinDone = 41u;

constexpr u8 kSubAmmStart = 10u;
constexpr u8 kSubAmmCam1 = 11u;
constexpr u8 kSubAmmCam2 = 12u;
constexpr u8 kSubAmmWaitCam = 13u;
constexpr u8 kSubAmmRemarks = 14u;
constexpr u8 kSubAmmWaitMsg = 15u;
constexpr u8 kSubAmmLock = 16u;
constexpr u8 kSubAmmUnlock = 17u;
constexpr u8 kSubAmmLateStart = 20u;
constexpr u8 kSubAmmLateBattle = 21u;
constexpr u8 kSubAmmLateScript = 22u;
constexpr u8 kSubAmmLateDone = 23u;
constexpr u8 kSubAmmOutroStart = 30u;
constexpr u8 kSubAmmOutroBattle = 31u;
constexpr u8 kSubAmmOutroEnd = 32u;
constexpr u8 kSubAmmOutroScroll = 33u;
constexpr u8 kSubAmmOutroDone = 34u;
constexpr u8 kSubAmmPrompt = 46u;
constexpr u8 kSubAmmPromptWait = 47u;

constexpr u8 kVarCue4 = 4u;
constexpr u8 kVarCue5 = 5u;
constexpr u8 kVarCue6 = 6u;
constexpr u8 kVarCue7 = 7u;
constexpr u8 kVarCue9 = 9u;
constexpr u8 kVarCue10 = 10u;
constexpr u8 kVarCue14 = 0x14u;
constexpr u8 kVarCue18 = 0x18u;
constexpr u8 kVarCue19 = 0x19u;
constexpr u8 kVarCue23 = 0x23u;
constexpr u8 kVarCue32 = 0x32u;

constexpr u16 kGameFlagBoarding = 0x16u;
constexpr u16 kGameFlagBoost = 0x20u;
constexpr u32 kEventBoostReset = 0x29u;
constexpr u8 kActorBoostCounter = 0x77u;
constexpr i32 kBgmAfterShip = 0x8F;
constexpr i32 kBgmAmmonite = 0xA4;
constexpr i32 kAmmCam1X = -0x32E;
constexpr i32 kAmmCam1Z = 0x8A;
constexpr i32 kAmmCam2X = -0x2AA;
constexpr u8 kAmmCamLayer = 0x28u;
constexpr i32 kAmmOffsetX = 0x30000;
constexpr i32 kAmmEncounterX = 0x348000;
constexpr i32 kAmmEncounterY = 0x258000;
constexpr i32 kEncounterAmmonite = 0x26;
constexpr u32 kMsgAmmPrompt = 0x0Bu;
constexpr u32 kMsgAmmGarr = 5u;
constexpr u32 kMsgAmmNina = 4u;
constexpr u32 kMsgAmmMomo = 3u;
constexpr u8 kBoostConsoleSub = 5u;
constexpr u32 kFlagSwitchLockBit = 42u;
constexpr u8 kTalkSubStart = 10u;
constexpr u8 kTalkSubWait = 11u;
constexpr u8 kBeachSubA = 50u;
constexpr u8 kBeachSubWait = 51u;
constexpr u8 kBeachSubB = 60u;

constexpr i32 kMarinerHutTileX = 68;
constexpr i32 kMarinerHutHalfY = 17;
constexpr i32 kBoatShopTileX = 61;
constexpr i32 kBoatShopHalfY = 87;
constexpr i32 kBoatStartTileX = 5;
constexpr i32 kBoatStartTileY = 93;
constexpr i32 kBoatPalTileX = 30;
constexpr i32 kShipBoostCounterX = 12;
constexpr i32 kShipBoostCounterY = 89;
constexpr i32 kShipBoostStartX = 4;
constexpr i32 kBoatWinTileX = 6;
constexpr i32 kBoatWinTileY = 92;

constexpr i32 kPresetBoostStart = 3;
constexpr i32 kPresetBoostFail = 6;
constexpr i32 kPresetBoostWin = 9;
constexpr i32 kPresetAmmOutro = 3;
constexpr i32 kPresetAmmLate = 4;
constexpr u8 kScrollAmmLate = 4u;
constexpr u8 kAmmSkipMode = 3u;
constexpr usize kMaxPartyOrder = 8u;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & kFlagBitMask)) & 1u) != 0u;
}

void SpawnActorIfFree(Host& h, const BlackShipOps& ops, u8 actor_type, u8 mode) noexcept {
    if (!ops.spawn_typed_actor) return;
    const u8 slot = h.find_free_spawned(h.user);
    if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, actor_type, mode);
}

void SpawnCamToVar3(Host& h, const BlackShipOps& ops, const SpawnCameraSpec& spec) noexcept {
    const u8 slot = h.find_free_spawned(h.user);
    if (slot != kSlotNone && ops.spawn_cam_spec) {
        ops.spawn_cam_spec(h.user, slot, spec);
        if (ops.set_script_var3_slot) ops.set_script_var3_slot(h.user, slot);
    }
}

void MarkExclusiveCharFlag(Host& h) noexcept {
    const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
    u32 keep = 0u;
    if (idx >= kCharFlagMinLow && idx <= kCharFlagMaxLow) {
        keep = kCharFlagBaseLow + static_cast<u32>(idx - kCharFlagMinLow);
    } else if (idx >= kCharFlagMinHigh && idx <= kCharFlagMaxHigh) {
        keep = kCharFlagBaseHigh + static_cast<u32>(idx - kCharFlagMinHigh);
    } else {
        return;
    }
    for (u32 bit = kCharFlagBaseLow; bit <= kCharFlagEnd; ++bit) {
        if (bit == keep)
            h.set_flag(h.user, bit);
        else
            h.clear_flag(h.user, bit);
    }
}

void StepShipBoardingLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubBoardHut:
        if (h.vars->bytes[0] == kVarCue6) {
            h.vars->bytes[2] = 2u;
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, kFlagMarinerHut);
            h.area_change(h.user, static_cast<i32>(kMarinerHutArea), TileCoord(kMarinerHutTileX),
                          TileHalfCoord(kMarinerHutHalfY), kAreaEntryLoad | kFacingUpRight);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->sub_step = kSubBoardFlash;
        }
        break;
    case kSubBoardFlash:
        if (h.window_busy(h.user) == 0u) WaitMessage(h, kMsgMarinerFlashback, kSubBoardPalette);
        break;
    case kSubBoardFade:
        if (h.vars->bytes[0] == kVarCue4) {
            h.set_ui_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = kSubBoardBlackout;
        }
        break;
    case kSubBoardBlackout:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 0u;
            h.set_area_draw_flags(h.user, 0u);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kGameFlagBoarding));
            WaitMessage(h, kMsgMarinerFlashback, kSubBoardShop);
        }
        break;
    case kSubBoardShop:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_game_request(h.user, kGameModeShop);
            h.cursor->sub_step = kSubBoardReturn;
        }
        break;
    case kSubBoardReturn:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_flag(h.user, kFlagShopDone);
            h.rebuild_party(h.user);
            MarkExclusiveCharFlag(h);
            h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(kBoatShopTileX),
                          TileHalfCoord(kBoatShopHalfY), kAreaEntryLoad | kFacingRight);
            h.cursor->sub_step = kSubBoardEndA;
        }
        break;
    default:
        break;
    }
}

void StepShipBoardingDone(Host& h) noexcept {
    if (h.game_request(h.user) != kRequestMessage) {
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        FinishScriptAndReset(h, true);
    }
}

void StepShipBoarding(Host& h) noexcept {
    if (h.cursor->sub_step == kSubBoardDone || h.cursor->sub_step == kSubBoardEndA ||
        h.cursor->sub_step == kSubBoardEndB) {
        StepShipBoardingDone(h);
        return;
    }
    if (h.cursor->sub_step >= kSubBoardHut) {
        StepShipBoardingLate(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[0] = 0u;
        h.vars->bytes[2] = 0u;
        h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(kBoatStartTileX),
                      TileCoord(kBoatStartTileY), kAreaEntryLoad);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        h.start_scroll(h.user, 0);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarCue5 && h.window_busy(h.user) == 0u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagBoarding));
            h.set_flag(h.user, kFlagShipEntered);
            h.set_flag(h.user, kFlagShipBoarded);
            FinishScriptAndReset(h, true);
        }
        break;
    case kSubBoardMsg:
        WaitMessage(h, kMsgBoardingIntro, kSubBoardDone);
        break;
    case kSubBoardPrompt:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 1);
            h.cursor->sub_step = kSubBoardHut;
        }
        break;
    default:
        break;
    }
}

void StepShipBoardingPalette(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step == kSubBoardPalette && h.game_request(h.user) != kRequestMessage) {
        if (ops.apply_greyscale_palette) ops.apply_greyscale_palette(h.user);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.vars->bytes[0] = 1u;
        h.vars->bytes[2] = 0u;
        h.cursor->sub_step = kSubBoardAfterPal;
    } else if (h.cursor->sub_step == kSubBoardAfterPal && h.vars->bytes[0] == 2u) {
        h.vars->bytes[2] = 0u;
        h.vars->bytes[0] = 0u;
        h.set_flag(h.user, kFlagBoatAfterShip);
        h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(kBoatPalTileX),
                      TileCoord(kBoatStartTileY), kAreaEntryLoad | kFacingUpRight);
        h.bgm_play(h.user, kBgmAfterShip, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        h.cursor->sub_step = kSubBoardFade;
    }
}

void StepBoostGameLate(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubBoostCheck: {
        if (h.game_request(h.user) == kRequestMessage) break;
        h.vars->bytes[0] = 1u;
        const u8 count = ops.boost_counter ? ops.boost_counter(h.user) : 0u;
        if (EvaluateBoostCounter(count)) {
            h.setup_party(h.user, kPresetBoostWin);
            h.set_flag(h.user, kFlagShipEntered);
            h.cursor->sub_step = kSubBoostWinWarp;
        } else {
            h.setup_party(h.user, kPresetBoostFail);
            h.cursor->sub_step = kSubBoostFailWarp;
        }
        break;
    }
    case kSubBoostFailWarp:
        if (h.vars->bytes[0] == kVarCue23) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[1] = 1u;
            h.area_change(h.user, static_cast<i32>(kAreaBlackShipBoostCounter), TileCoord(kShipBoostCounterX),
                          TileCoord(kShipBoostCounterY), kAreaEntryLoad | kFacingLeft);
            h.cursor->sub_step = kSubBoostFailDone;
        }
        break;
    case kSubBoostFailDone:
        if (h.vars->bytes[0] == kVarCue10) {
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = kVarCue10;
            h.vars->bytes[kVarSlot3] = 0u;
            if (ops.set_event_flag) ops.set_event_flag(h.user, kEventBoostReset);
            h.clear_flag(h.user, kFlagBoostIntroDone);
            h.clear_script(h.user);
            ReturnToStart(h);
            SpawnActorIfFree(h, ops, kActorBoostCounter, 0u);
        }
        break;
    case kSubBoostWarn:
        WaitMessage(h, kMsgBoostWarning, kSubBoostWarnDone);
        break;
    case kSubBoostWarnDone:
        if (h.game_request(h.user) != kRequestMessage) FinishScriptAndReset(h, true);
        break;
    case kSubBoostWinWarp:
        if (h.vars->bytes[0] == kVarCue14) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = kVar2BoostWin;
            h.set_flag(h.user, kFlagBoostWon);
            h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(kBoatWinTileX),
                          TileCoord(kBoatWinTileY), kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = kSubBoostWinDone;
        }
        break;
    default:
        break;
    }
}

void StepBoostGameStart(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubBoostStart:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kGameFlagBoost));
        h.setup_party(h.user, kPresetBoostStart);
        h.cursor->sub_step = kSubBoostWarp;
        break;
    case kSubBoostWarp:
        if (h.vars->bytes[0] == kVarCue4) {
            h.vars->bytes[2] = 2u;
            h.area_change(h.user, static_cast<i32>(kAreaBlackShipBoostCounter), TileCoord(kShipBoostStartX),
                          TileCoord(1), kAreaEntryLoad | kFacingDownRight);
            h.cursor->sub_step = kSubBoostScroll;
        }
        break;
    case kSubBoostScroll:
        h.start_scroll(h.user, 0);
        h.cursor->sub_step = kSubBoostReturn;
        break;
    case kSubBoostReturn:
        if (h.vars->bytes[0] == kVarCue10) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 1u;
            h.set_flag(h.user, kFlagBoostStarted);
            h.area_change(h.user, static_cast<i32>(kAreaBlackShipBoostCounter), TileCoord(kShipBoostCounterX),
                          TileCoord(kShipBoostCounterY), kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = kSubBoostFinish;
        }
        break;
    case kSubBoostFinish:
        if (h.vars->bytes[0] == kVarCue10) {
            h.set_flag(h.user, kFlagBoostReady);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = kVarCue10;
            h.vars->bytes[kVarSlot3] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
            SpawnActorIfFree(h, ops, kActorBoostCounter, 0u);
        }
        break;
    default:
        break;
    }
}

void StepBoostGame(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubBoostCheck) {
        StepBoostGameLate(h, ops);
        return;
    }
    if (h.cursor->sub_step >= kSubBoostStart) {
        StepBoostGameStart(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        WaitMessage(h, kMsgBoostIntro, 1u);
        break;
    case 1u:
        if (h.game_request(h.user) != kRequestMessage) FinishScriptAndReset(h, true);
        break;
    case 2u:
        if (h.game_request(h.user) != kRequestMessage) {
            SpawnActorIfFree(h, ops, kActorBoostCounter, 2u);
            WaitMessage(h, kMsgBoostCounter, kSubBoostIntroDone);
        }
        break;
    case kSubBoostIntroDone:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, kFlagBoostIntroDone);
            h.vars->bytes = {kVarCue10, 0u, kVarCue10, 0u};
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepAmmoniteRemarks(Host& h, const BlackShipOps& ops) noexcept {
    if (h.vars->bytes[0] != kVarCue9) return;
    std::array<u8, kMaxPartyOrder> order{};
    std::array<u32, kMaxPartyOrder> msgs{};
    const usize n = ops.party_order ? ops.party_order(h.user, order) : 0u;
    const usize msg_count = CollectAmmonitePartyMessages(std::span<const u8>{order.data(), n}, msgs);
    for (usize i = 0u; i < msg_count; ++i) h.start_message(h.user, msgs[i]);
    h.set_game_request(h.user, kRequestMessage);
    h.cursor->sub_step = kSubAmmWaitMsg;
}

void StepAmmoniteMid(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubAmmCam2:
        if (h.vars->bytes[0] == kVarCue6) {
            h.setup_party(h.user, 2);
            SpawnCamToVar3(h, ops, {kAmmCam2X, 0, kAngle45, kAmmCamLayer});
            h.cursor->sub_step = kSubAmmWaitCam;
        }
        break;
    case kSubAmmWaitCam: {
        const u8 slot = ops.script_var3_slot ? ops.script_var3_slot(h.user) : kSlotNone;
        const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
        if (flags == 0u && (!ops.camera_moving || ops.camera_moving(h.user) == 0u)) {
            h.vars->bytes[0] = kVarCue7;
            h.cursor->sub_step = kSubAmmRemarks;
        }
        break;
    }
    case kSubAmmRemarks:
        StepAmmoniteRemarks(h, ops);
        break;
    case kSubAmmWaitMsg:
        if (h.game_request(h.user) == kRequestIdle) {
            h.vars->bytes[0] = kVarCue10;
            h.cursor->sub_step = kSubAmmLock;
        }
        break;
    case kSubAmmLock:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.cursor->sub_step = kSubAmmUnlock;
        break;
    default:
        break;
    }
}

void StepAmmoniteEarly(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubAmmCam2) {
        StepAmmoniteMid(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (!ops.member2_field_mode || ops.member2_field_mode(h.user) != kAmmSkipMode) {
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagAmmonitePreDone);
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 2u:
        h.vars->bytes[0] = 0u;
        FinishScriptAndReset(h, false);
        break;
    case kSubAmmStart:
        h.seq_stop(h.user, 0, 0);
        h.bgm_play(h.user, kBgmAmmonite, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        h.setup_party(h.user, 1);
        h.start_scroll(h.user, 0);
        h.cursor->sub_step = kSubAmmCam1;
        break;
    case kSubAmmCam1:
        if (h.vars->bytes[0] == 2u) {
            SpawnCamToVar3(h, ops, {kAmmCam1X, 0, kAmmCam1Z, kAmmCamLayer});
            h.cursor->sub_step = kSubAmmCam2;
        }
        break;
    default:
        break;
    }
}

void StepAmmoniteOutro(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubAmmOutroStart:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.setup_party(h.user, kPresetAmmOutro);
            h.cursor->sub_step = kSubAmmOutroBattle;
        }
        break;
    case kSubAmmOutroBattle:
        if (h.vars->bytes[0] == 1u) {
            const i32 m2x = ops.member2_pos_x ? ops.member2_pos_x(h.user) : 0;
            h.battle_encounter(h.user, m2x + kAmmOffsetX, kAmmEncounterY, kEncounterAmmonite);
            h.battle_scripted(h.user, static_cast<i32>(kBattleAmmonite));
            h.cursor->sub_step = kSubAmmOutroEnd;
        }
        break;
    case kSubAmmOutroEnd:
        if (h.vars->bytes[0] == kVarCue5) {
            h.set_flag(h.user, kFlagAmmoniteDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            FinishScriptAndReset(h, false);
        }
        break;
    case kSubAmmOutroScroll:
        h.vars->bytes[0] = 0u;
        h.start_scroll(h.user, 2);
        h.set_flag(h.user, kFlagAmmoniteDone);
        h.cursor->sub_step = kSubAmmOutroDone;
        break;
    case kSubAmmPrompt:
        WaitMessage(h, kMsgAmmPrompt, kSubAmmPromptWait);
        break;
    case kSubAmmPromptWait:
        if (h.game_request(h.user) == kRequestIdle) {
            h.vars->bytes[2] = 0u;
            h.cursor->sub_step = 0u;
        }
        break;
    default:
        break;
    }
}

void StepAmmoniteLate(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubAmmOutroStart) {
        StepAmmoniteOutro(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case kSubAmmLateStart:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.setup_party(h.user, kPresetAmmLate);
            h.start_scroll(h.user, kScrollAmmLate);
            h.cursor->sub_step = kSubAmmLateBattle;
        }
        break;
    case kSubAmmLateBattle:
        if (h.vars->bytes[0] == kVarCue18) {
            h.set_flag(h.user, kFlagAmmoniteStarted);
            h.battle_encounter(h.user, kAmmEncounterX, kAmmEncounterY, kEncounterAmmonite);
            h.cursor->sub_step = kSubAmmLateScript;
        }
        break;
    case kSubAmmLateScript:
        if (h.vars->bytes[0] == kVarCue19) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleAmmonite));
            h.cursor->sub_step = kSubAmmLateDone;
        }
        break;
    default:
        break;
    }
}

} // namespace

bool EvaluateBoostCounter(u8 counter_value) noexcept {
    return counter_value >= static_cast<u8>(kBoostTarget - kBoostTolerance) &&
           counter_value <= static_cast<u8>(kBoostTarget + kBoostTolerance);
}

u8 CheckBoostConsole(u8 lead_char_id) noexcept {
    return lead_char_id == kCharMomoId ? kBoostConsoleSub : 0u;
}

bool CanToggleShipSwitch(u64 flags) noexcept {
    return !HasFlag(flags, kFlagSwitchLockBit);
}

usize CollectAmmonitePartyMessages(std::span<const u8> party_order, std::span<u32> out_msgs) noexcept {
    usize written = 0u;
    const auto push_if_present = [&](u8 char_id, u32 msg_id) {
        if (written >= out_msgs.size()) return;
        for (u8 id : party_order) {
            if (id == char_id) {
                out_msgs[written++] = msg_id;
                return;
            }
        }
    };
    push_if_present(kCharGarrId, kMsgAmmGarr);
    push_if_present(kCharNinaAdultId, kMsgAmmNina);
    push_if_present(kCharMomoId, kMsgAmmMomo);
    push_if_present(kCharReiId, 2u);
    return written;
}

void StepShipTalkOrBeach(BlackShipStep step, Host& host) noexcept {
    if (step == BlackShipStep::ShipTalk) {
        if (host.cursor->sub_step == kTalkSubStart && host.game_request(host.user) != kRequestMessage) {
            host.vars->bytes[0] = kVarCue32;
            host.cursor->sub_step = kTalkSubWait;
        } else if (host.cursor->sub_step == kTalkSubWait && host.vars->bytes[1] == kVarCue10) {
            host.vars->bytes[1] = 0u;
            host.clear_script(host.user);
            ReturnToStart(host);
        }
        return;
    }
    if (host.cursor->sub_step == kBeachSubA)
        WaitMessage(host, kMsgBeachPromptA, kBeachSubWait);
    else if (host.cursor->sub_step == kBeachSubB)
        WaitMessage(host, kMsgBeachPromptB, kBeachSubWait);
    else if (host.cursor->sub_step == kBeachSubWait && host.game_request(host.user) != kRequestMessage) {
        host.clear_script(host.user);
        ReturnToStart(host);
    }
}

void StepBlackShipChapter(Host& host, const BlackShipOps& ops) noexcept {
    const auto step = static_cast<BlackShipStep>(host.cursor->step);
    if (step == BlackShipStep::ShipTalk || step == BlackShipStep::BeachPrompt) {
        StepShipTalkOrBeach(step, host);
        return;
    }
    switch (step) {
    case BlackShipStep::ShipBoarding:
        if (host.cursor->sub_step == kSubBoardPalette || host.cursor->sub_step == kSubBoardAfterPal)
            StepShipBoardingPalette(host, ops);
        else
            StepShipBoarding(host);
        break;
    case BlackShipStep::BoostGame:
        StepBoostGame(host, ops);
        break;
    case BlackShipStep::ShipLaunch:
        host.set_flag(host.user, kFlagLaunchDone);
        host.set_flag(host.user, kFlagShipLaunched);
        FinishScriptAndReset(host, true);
        break;
    case BlackShipStep::ShipDeck:
        host.set_flag(host.user, kFlagDeckDone);
        host.set_flag(host.user, kFlagSwitchComplete);
        FinishScriptAndReset(host, true);
        break;
    case BlackShipStep::ShipCabins:
        host.set_flag(host.user, kFlagCabinsDone);
        FinishScriptAndReset(host, true);
        break;
    case BlackShipStep::Ammonite:
        if (host.cursor->sub_step <= kSubAmmLock)
            StepAmmoniteEarly(host, ops);
        else
            StepAmmoniteLate(host, ops);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
