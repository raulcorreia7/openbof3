#pragma once

// [bof3:arena.emitai] Source: SCENA05 / BOSS021 (emi/scenario/scena05/00 :: Boss021_Emitai)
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

inline void ChangeEmitaiFacing(Host& h, i32 x_tile, i32 y_tile, i32 base_flags, i32 facing1, i32 facing2,
                               bool clear_prev, u8 prev_val = 0u) noexcept {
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

inline void StepEmitaiIntro(Host& h, const EmitaiOps& ops) noexcept {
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

inline void StepEmitaiSweep(Host& h, const EmitaiOps& ops) noexcept {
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

inline void StepEmitaiFinish(Host& h) noexcept {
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

inline void StepEmitaiMatchEnd(Host& h) noexcept {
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

inline void StepEmitaiFight(Host& h, const EmitaiOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubStartSweep) {
        StepEmitaiIntro(h, ops);
    } else if (h.cursor->sub_step <= kSubSweepEndSe) {
        StepEmitaiSweep(h, ops);
    } else {
        StepEmitaiMatchEnd(h);
    }
}

} // namespace bof3::story::emitai_match
