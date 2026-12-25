#pragma once

// [bof3:wyndia.lower] Source: SCENA03 (emi/scenario/scena03/00 :: Scene_CheckWyndiaCell)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::wyndia_lower {

inline constexpr u32 kMsgWyndiaLower = 32u;

inline constexpr u8 kSubLowerWarp = 3u;
inline constexpr u8 kSubLowerWaitWarp = 4u;
inline constexpr u8 kSubLowerWaitMsgReq = 5u;
inline constexpr u8 kSubLowerCutWarp = 6u;
inline constexpr u8 kSubLowerCutWait = 7u;
inline constexpr u8 kSubLowerFinish = 8u;
inline constexpr u8 kSubLowerMsgDone = 10u;
inline constexpr u8 kVarLowerFadeCue = 4u;
inline constexpr u8 kVarLowerFinishCue = 0x0Fu;
inline constexpr u16 kLowerFadeTicks = 60u;
inline constexpr u16 kLowerMsgRequestCode = 0x33u;
inline constexpr u16 kGameFlagLowerClear = 0x100u;
inline constexpr u32 kFlagLowerIntro = 0x15u;
inline constexpr i32 kLowerTileX = 45;
inline constexpr i32 kLowerTileY = 40;

inline void StepWyndiaLowerLate(Host& h) noexcept {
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

inline void StepWyndiaLower(Host& h) noexcept {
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
