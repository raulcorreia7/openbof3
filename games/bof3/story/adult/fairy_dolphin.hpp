#pragma once

// [bof3:steel_beach.dolphin] Source: SCENA10 / COMMU00 (emi/scenario/scena10/00 :: Scene_Scenario10TestArriveTrigger)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::fairy_dolphin {

inline constexpr u8 kSubDolphinWaitFade = 3u;
inline constexpr u8 kSubDolphinWaitXa = 4u;
inline constexpr u8 kSubDolphinFadeIn = 5u;
inline constexpr u8 kSubDolphinFinish = 6u;
inline constexpr u8 kVarDolphinStart = 3u;
inline constexpr u8 kVarDolphinMid = 0x0Du;
inline constexpr u8 kVarDolphinFade = 0x10u;
inline constexpr u8 kCursorFlagClearMask = 0xFEu;
inline constexpr i32 kDolphinReturnTileX = 0x2D;
inline constexpr i32 kDolphinReturnTileY = 0x5E;

inline void StepFairyDolphin(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == kVarDolphinStart) {
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarDolphinMid) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarDolphinFade) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = kSubDolphinWaitFade;
        }
        break;
    case kSubDolphinWaitFade:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.rebuild_party(h.user);
            h.bgm_pause(h.user, h.bgm_id(h.user));
            h.xa_start(h.user, 0, 1);
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = kSubDolphinWaitXa;
        }
        break;
    case kSubDolphinWaitXa:
        if (h.xa_idle(h.user) != 0u) {
            h.bgm_resume(h.user, h.bgm_id(h.user));
            h.cursor->flags = static_cast<u8>(h.cursor->flags & kCursorFlagClearMask);
            h.set_flag(h.user, 2u);
            h.area_change(h.user, static_cast<i32>(kAreaFairyVillageDolphin),
                          TileCoord(kDolphinReturnTileX) + kCoordHalf, TileCoord(kDolphinReturnTileY),
                          kAreaEntryLoad | kFacingRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = kSubDolphinFadeIn;
        }
        break;
    case kSubDolphinFadeIn:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = kSubDolphinFinish;
        }
        break;
    case kSubDolphinFinish:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.clear_script(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::story::fairy_dolphin
