#pragma once

// [bof3:caer_xhan.oasis] Source: SCENA14 (emi/scenario/scena14/00 :: Scene_Scenario14TestArriveTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::desert_lift {

inline constexpr u32 kMsgOasis = 21u;

inline constexpr u8 kSubOasisWaitTimer = 3u;
inline constexpr u8 kSubOasisWalkNorth = 4u;
inline constexpr u8 kSubOasisSecondBeat = 5u;
inline constexpr u8 kSubOasisReturnCamp = 6u;
inline constexpr u8 kSubOasisFadeOut = 7u;
inline constexpr u8 kSubOasisShowMsg = 8u;
inline constexpr u8 kSubOasisClearFatigue = 9u;
inline constexpr u8 kSubOasisWarpRest = 10u;
inline constexpr u8 kSubOasisFadeIn = 11u;
inline constexpr u8 kSubOasisFinish = 12u;

inline constexpr u8 kVarOasisIntroDone = 8u;
inline constexpr u8 kVarOasisNorthCue = 0x0Au;
inline constexpr u8 kVarOasisSecondCue = 0x18u;
inline constexpr u8 kVarOasisCampCue = 0x1Bu;
inline constexpr u8 kVarOasisFadeCue = 0x24u;
inline constexpr u8 kRequestOasisRest = 6u;

inline constexpr u32 kFlagOasisIntro = 0x0Au;
inline constexpr u32 kFlagOasisSecond = 0x0Bu;
inline constexpr u32 kFlagOasisRestDone = 0x0Cu;

inline constexpr i32 kOasisEntryHalfX = 60;
inline constexpr i32 kOasisEntryHalfY = 55;
inline constexpr i32 kOasisIntroHalfX = 21;
inline constexpr i32 kOasisIntroTileY = 35;
inline constexpr i32 kOasisNorthHalfX = 60;
inline constexpr i32 kOasisNorthTileY = 13;
inline constexpr i32 kOasisSecondTileX = 26;
inline constexpr i32 kOasisSecondTileY = 25;
inline constexpr i32 kOasisCampTileX = 59;
inline constexpr i32 kOasisCampHalfY = 54;
inline constexpr i32 kOasisRestTileX = 60;
inline constexpr i32 kOasisRestTileY = 57;

struct OasisOps {
    void (*clear_nina_fatigue)(void* user){};
    void (*thread_wait_one)(void* user){};
};

inline void StepOasisLate(Host& h, const OasisOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubOasisFadeOut:
        if (h.vars->bytes[0] == kVarOasisFadeCue) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubOasisShowMsg;
        }
        break;
    case kSubOasisShowMsg:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            WaitMessage(h, kMsgOasis, kSubOasisClearFatigue);
        }
        break;
    case kSubOasisClearFatigue:
        if (h.game_request(h.user) != kRequestMessage) {
            ops.clear_nina_fatigue(h.user);
            h.rebuild_party(h.user);
            ops.thread_wait_one(h.user);
            h.set_game_request(h.user, kRequestOasisRest);
            h.cursor->sub_step = kSubOasisWarpRest;
        }
        break;
    case kSubOasisWarpRest:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_script(h.user);
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, kFlagOasisRestDone);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileCoord(kOasisRestTileX), TileCoord(kOasisRestTileY),
                          kFacingUp);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = kSubOasisFadeIn;
        }
        break;
    case kSubOasisFadeIn:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubOasisFinish;
        }
        break;
    case kSubOasisFinish:
        if (h.window_busy(h.user) == 0u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepOasis(Host& h, const OasisOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 2u) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileHalfCoord(kOasisEntryHalfX),
                          TileHalfCoord(kOasisEntryHalfY), kAreaEntryLoad | kFacingUp);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarOasisIntroDone) {
            h.set_flag(h.user, kFlagOasisIntro);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileHalfCoord(kOasisIntroHalfX),
                          TileCoord(kOasisIntroTileY), kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = kSubOasisWaitTimer;
        }
        break;
    case kSubOasisWaitTimer:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = kSubOasisWalkNorth;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case kSubOasisWalkNorth:
        if (h.vars->bytes[0] == kVarOasisNorthCue) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileHalfCoord(kOasisNorthHalfX),
                          TileCoord(kOasisNorthTileY), kAreaEntryLoad | kFacingRight);
            h.cursor->sub_step = kSubOasisSecondBeat;
        }
        break;
    case kSubOasisSecondBeat:
        if (h.vars->bytes[0] == kVarOasisSecondCue) {
            h.set_flag(h.user, kFlagOasisSecond);
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileCoord(kOasisSecondTileX),
                          TileCoord(kOasisSecondTileY), kAreaEntryLoad | kFacingDownRight);
            h.cursor->sub_step = kSubOasisReturnCamp;
        }
        break;
    case kSubOasisReturnCamp:
        if (h.vars->bytes[0] == kVarOasisCampCue) {
            h.area_change(h.user, static_cast<i32>(kAreaOasis), TileCoord(kOasisCampTileX),
                          TileHalfCoord(kOasisCampHalfY), kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = kSubOasisFadeOut;
        }
        break;
    default:
        StepOasisLate(h, ops);
        break;
    }
}

} // namespace bof3::story::desert_lift
