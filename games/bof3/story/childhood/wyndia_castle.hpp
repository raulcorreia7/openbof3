#pragma once

// [bof3:wyndia.castle] Source: SCENA03 (emi/scenario/scena03/00 :: Scene_CheckWyndiaStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::wyndia_castle {

inline constexpr u8 kSubCastleWarpBalcony = 3u;
inline constexpr u8 kSubCastleWaitTimer = 4u;
inline constexpr u8 kSubCastleFadeIn = 7u;
inline constexpr u8 kSubCastleFinish = 10u;
inline constexpr u8 kVarCastleCue08 = 0x08u;
inline constexpr u8 kVarCastleCue11 = 0x11u;
inline constexpr u32 kFlagCastleTemp = 0x3Eu;
inline constexpr u32 kFlagCastleCleared = 3u;
inline constexpr u16 kCastleWaitTicks = 180u;
inline constexpr i32 kCastleHallTileX = 30;
inline constexpr i32 kCastleHallTileY = 39;
inline constexpr i32 kCastleBalconyHalfX = 89;
inline constexpr i32 kCastleBalconyTileY = 16;

struct CastleOps {
    u8 (*camera_moving)(void* user){};
};

inline void StepWyndiaCastle(Host& h, const CastleOps& ops) noexcept {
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
