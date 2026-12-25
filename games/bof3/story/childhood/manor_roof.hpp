#pragma once

// [bof3:mcneil_manor.roof] Source: SCENA02 (emi/scenario/scena02/00 :: Scene_CheckManorStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::manor_infiltration {

inline constexpr u8 kSubRoofScrollEnd = 6u;
inline constexpr u8 kSubRoofFinish = 7u;
inline constexpr u8 kSubRoofClimbStart = 15u;
inline constexpr u8 kSubRoofClimbWarp = 16u;
inline constexpr u8 kSubRoofClimbScroll = 17u;
inline constexpr u8 kSubRoofTurnRight = 18u;
inline constexpr u8 kSubRoofTurnPause = 19u;
inline constexpr u8 kSubRoofTurnLeft = 20u;
inline constexpr u8 kSubRoofTurnWarp = 21u;
inline constexpr u8 kSubRoofTurnDone = 22u;

inline constexpr u8 kVarRoofCue6 = 6u;
inline constexpr u8 kVarRoofCue7 = 7u;
inline constexpr u8 kVarRoofCue9 = 9u;
inline constexpr u8 kVarRoofCue12 = 0x12u;
inline constexpr u8 kVarRoofCue17 = 0x17u;
inline constexpr u8 kVarRoofCue18 = 0x18u;
inline constexpr u8 kVarRoofCue1A = 0x1Au;
inline constexpr u8 kRoofTurnPauseTicks = 6u;
inline constexpr u8 kRoofWaitFieldMode = 7u;
inline constexpr i32 kRoofTurnTargetRight = 0x5A;
inline constexpr i32 kRoofTurnTargetLeft = 0x28;
inline constexpr u32 kFlagRoofReached = 0x15u;

inline constexpr i32 kRoofStartTileX = 0x38;
inline constexpr i32 kRoofFinishTileX = 0x37;
inline constexpr i32 kRoofClimbTileX = 0x28;
inline constexpr i32 kRoofTurnTileX = 0x27;
inline constexpr i32 kRoofTileY7 = 7;
inline constexpr i32 kRoofTileY9 = 9;

struct RoofOps {
    u8 (*member1_field_mode)(void* user){};
    i32 (*camera_turn_z)(void* user, i32 target, i32 step){};
};

inline void StepManorRoofTurn(Host& h, const RoofOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubRoofTurnRight:
        if (h.vars->bytes[0] == kVarRoofCue17 && ops.camera_turn_z(h.user, kRoofTurnTargetRight, 2) == 0) {
            h.cursor->sub_step = kSubRoofTurnPause;
            h.vars->bytes[3] = 0u;
        }
        break;
    case kSubRoofTurnPause:
        if (++h.vars->bytes[3] == kRoofTurnPauseTicks) {
            h.vars->bytes[3] = 0u;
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

inline void StepManorRoofClimb(Host& h, const RoofOps& ops) noexcept {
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

inline void StepManorRoof(Host& h, const RoofOps& ops) noexcept {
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
