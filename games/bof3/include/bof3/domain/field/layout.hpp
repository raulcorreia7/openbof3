#pragma once

#include <bof3/types.hpp>

namespace bof3::domain::field {

// Fixed LP64 offsets verified against decomp headers and objdump -dr on slus_004_22 and emi+etc+game+00.
inline constexpr u32 kScratchpadBaseAddr = 0x1F800000u;
inline constexpr u32 kAreaMapBundleAddr = 0x80104000u;
inline constexpr usize kScratchpadSwapWordOffset = 0x0Cu; // g_ScratchPad.cells.words[3]

inline constexpr usize kMapBundleWidthOffset = 0x00u;  // u8 width
inline constexpr usize kMapBundleScrollOffset = 0x1Eu; // u16 scroll

inline constexpr usize kAreaMapCellCodesOffset = 0x00u;   // u8* cell_codes
inline constexpr usize kAreaMapTileOriginXOffset = 0x08u; // i16 tile_origin_x
inline constexpr usize kAreaMapTileOriginYOffset = 0x0Au; // i16 tile_origin_y
inline constexpr usize kAreaMapGridColumnOffset = 0x0Cu;  // i16 grid_column
inline constexpr usize kAreaMapGridRowOffset = 0x0Eu;     // i16 grid_row

inline constexpr usize kAreaCellStride = 0x04u;
inline constexpr i32 kAreaCellGridRows = 56;
inline constexpr i32 kAreaCellGridCols = 28;

inline constexpr usize kPacketListStride = 0x10u; // LP64 AreaCellPacketList (head + tail ptrs)
inline constexpr usize kPacketListTailOffset = 0x08u;
inline constexpr usize kPacketListBankCount = 6u;
inline constexpr usize kPacketListRowStride = kPacketListStride * kPacketListBankCount; // 0x60

inline constexpr usize kCameraAngleXOffset = 0x00u;  // u16/i16
inline constexpr usize kCameraAngleYOffset = 0x02u;  // u16/i16
inline constexpr usize kCameraAngleZOffset = 0x04u;  // u16/i16
inline constexpr usize kCameraScrollXOffset = 0x30u; // i32
inline constexpr usize kCameraScrollYOffset = 0x34u; // i32
inline constexpr usize kCameraHeightOffset = 0x40u;  // i32

inline constexpr usize kCameraMotionSpeedOffset = 0x06u;        // i16
inline constexpr usize kCameraMotionHeightDeltaOffset = 0x08u;  // i16
inline constexpr usize kCameraMotionMovingOffset = 0x0Au;       // u8
inline constexpr usize kCameraMotionRefreshCountOffset = 0x0Bu; // u8

inline constexpr usize kGameCurrentActorOffset = 0x3F0u;      // PartyMember* g_Game.current
inline constexpr usize kActorPosZIntOffset = 0x3Eu;           // i16 pos.z.part.integer
inline constexpr usize kSysThreadRequestOffset = 0x80u;       // u8 request
inline constexpr usize kSysThreadWindowEffectOffset = 0x120u; // u16 active window effect

inline constexpr usize kScrollModeOffset = 0x01u;        // u8 vars[0] / g_AreaScrollMode
inline constexpr usize kScrollStepOffset = 0x02u;        // u8 vars[1] / g_AreaScrollStep
inline constexpr usize kScrollVar0Offset = 0x03u;        // u8 vars[0] (base.vars[0] at +0x03)
inline constexpr usize kScrollVar3Offset = 0x06u;        // u8 base.vars[3]
inline constexpr usize kScrollDirectionOffset = 0x08u;   // u8 base.direction
inline constexpr usize kScrollVelZOffset = 0x14u;        // i32 base.vel.z
inline constexpr usize kScrollPosXOffset = 0x34u;        // i32 base.pos.x.fixed
inline constexpr usize kScrollPosYOffset = 0x38u;        // i32 base.pos.y.fixed
inline constexpr usize kScrollPosZIntOffset = 0x3Eu;     // i16 base.pos.z.part.integer
inline constexpr usize kScrollScriptFlagsOffset = 0x88u; // GameReset*
inline constexpr usize kScrollScriptIndexOffset = 0x8Bu; // u8 script_index
inline constexpr usize kScrollMoveModeOffset = 0x8Cu;    // u8 move_mode
inline constexpr usize kScrollScriptDirOffset = 0x8Du;   // u8 direction
inline constexpr usize kScrollStepsOffset = 0x8Fu;       // u8 steps

inline constexpr usize kActorCallbackIndexOffset = 0x8Au; // u8
inline constexpr usize kActorMessageIdOffset = 0x8Cu;     // u16

inline constexpr usize kCameraOrbitZOffset = 0x08u; // i32 vz in VECTOR

inline constexpr i32 kAreaCellOrigin = 0x4000;
inline constexpr i32 kAngleMask = 0x0FFF;
inline constexpr i32 kAngle45 = 512;
inline constexpr i32 kCameraOrbitBiasXOffset = 682; // 0x2AA

struct FacingOffset {
    i32 x = 0;
    i32 y = 0;
};

struct SVector {
    i16 vx = 0;
    i16 vy = 0;
    i16 vz = 0;
    i16 pad = 0;
};

} // namespace bof3::domain::field
