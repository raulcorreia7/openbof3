#pragma once

#include <bof3/gfx_ui_ops.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::ui {

using gfx_ui_ops::add_prim;
using gfx_ui_ops::make_clut;
using gfx_ui_ops::make_tpage;
using gfx_ui_ops::PrimOps;
using gfx_ui_ops::read_at;
using gfx_ui_ops::Rect16;
using gfx_ui_ops::set_rgb;
using gfx_ui_ops::set_semi_trans;
using gfx_ui_ops::set_xy;
using gfx_ui_ops::write_at;

using VoidCallback = void (*)();
using RepeatedButtonsFn = i32 (*)(u16);
using WaitMarkerFn = void (*)(i16, i16);
using CursorDrawFn = void (*)(u16, u16, i32);
using TextDrawAtFn = u8* (*)(i32, i32, u8*);
using OpenTaskFn = void (*)(u32 panel_index, u32 mode);
using HookSelectionFn = i8 (*)(i8 selection, u8 step_id, i8 last_row);
using AreaLoadsFn = u8* const* (*)();
using HostPtrFn = void* (*)(u32);

// Verified LP64 offsets for MessageState (size 0x48).
inline constexpr usize kMsgStateOffset = 0x00u;
inline constexpr usize kMsgStepOffset = 0x01u;
inline constexpr usize kMsgChoiceModeOffset = 0x02u;
inline constexpr usize kMsgChoiceStepOffset = 0x03u;
inline constexpr usize kMsgFlagsOffset = 0x04u;
inline constexpr usize kMsgCountOffset = 0x06u;
inline constexpr usize kMsgReturnCountOffset = 0x07u;
inline constexpr usize kMsgRequestOffset = 0x08u;
inline constexpr usize kMsgChoiceTimerOffset = 0x0Au;
inline constexpr usize kMsgEntryOffset = 0x10u;
inline constexpr usize kMsgCursorOffset = 0x18u;
inline constexpr usize kMsgReturnCursorOffset = 0x20u;
inline constexpr usize kMsgPhaseOffset = 0x28u;
inline constexpr usize kMsgIndexOffset = 0x29u;
inline constexpr usize kMsgChoiceBobOffset = 0x2Au;
inline constexpr usize kMsgChoiceBlinkOffset = 0x2Bu;
inline constexpr usize kMsgWindowOffset = 0x2Cu;
inline constexpr usize kMsgTextXOffset = kMsgWindowOffset + 0x00u;
inline constexpr usize kMsgTextYOffset = kMsgWindowOffset + 0x02u;
inline constexpr usize kMsgOriginXOffset = kMsgWindowOffset + 0x04u;
inline constexpr usize kMsgOriginYOffset = kMsgWindowOffset + 0x06u;
inline constexpr usize kMsgStepIdOffset = 0x34u;
inline constexpr usize kMsgWinPanelIndexOffset = kMsgWindowOffset + 0x09u;
inline constexpr usize kMsgWinLastRowOffset = kMsgWindowOffset + 0x0Au;
inline constexpr usize kMsgWinSelectionOffset = kMsgWindowOffset + 0x0Bu;
inline constexpr usize kMsgCueCounterOffset = kMsgWindowOffset + 0x0Cu;
inline constexpr usize kMsgCueTimerOffset = 0x3Au;
inline constexpr usize kMsgPanelPlacementOffset = 0x3Eu;
inline constexpr usize kMsgChoiceRowYOffset = 0x3Fu;

// Verified LP64 offsets for MenuPanelTask (size 0x28).
inline constexpr usize kPanelTaskStride = 0x28u;
inline constexpr usize kPanelModeOffset = 0x02u;
inline constexpr usize kPanelStateOffset = 0x03u;
inline constexpr usize kPanelPosXOffset = 0x04u;
inline constexpr usize kPanelPosYOffset = 0x06u;
inline constexpr usize kPanelItemTypeOffset = 0x08u;
inline constexpr usize kPanelItemDimmedOffset = 0x09u;
inline constexpr usize kPanelItemGroupOffset = 0x0Au;
inline constexpr usize kPanelItemFirstOffset = 0x0Bu;
inline constexpr usize kPanelItemCursorOffset = 0x0Cu;
inline constexpr usize kPanelFlagsOffset = 0x0Du;
inline constexpr usize kPanelLayerOffset = 0x0Fu;
inline constexpr usize kPanelBoxWOffset = 0x0Au;
inline constexpr usize kPanelBoxHOffset = 0x0Bu;
inline constexpr usize kPanelMsgIdOffset = 0x10u;
inline constexpr usize kPanelMsgWOffset = 0x12u;
inline constexpr usize kPanelListTabsOffset = 0x10u;
inline constexpr usize kPanelListScrollOffset = 0x12u;
inline constexpr usize kPanelCellsOffset = 0x10u;
inline constexpr usize kPanelItemTableOffset = 0x20u;

inline constexpr usize kPadPressedOffset = 0x04u;
inline constexpr usize kBattleOwnerOffset = 0x0Au;
inline constexpr usize kGameAreaIdOffset = 0x00u;
inline constexpr usize kAreaLoadStepsOffset = 0x68u;

inline constexpr u16 kPadUp = 0x1000u;
inline constexpr u16 kPadDown = 0x4000u;
inline constexpr usize kMenuInputConfirm = 7u;
inline constexpr usize kMenuInputCancel = 8u;

enum class MessageStateKind : u8 {
    RunScript = 0u,
    WaitTimer = 1u,
    End = 2u,
    Page = 3u,
    Choice = 4u,
    ScrollChoice = 5u,
    BoxEnd = 7u,
};

enum class PanelState : u8 {
    Idle = 0u,
    Opening = 1u,
    Open = 2u,
    Closing = 3u,
    Closed = 4u,
};

// MessageState flag bits.
inline constexpr u16 kFlagTimerActive = 0x0001u;
inline constexpr u16 kFlagConfirm = 0x0002u;
inline constexpr u16 kFlagSelection = 0x0004u;
inline constexpr u16 kFlagRequestPending = 0x0008u;
inline constexpr u16 kFlagNoInputWait = 0x0010u;
inline constexpr u16 kFlagAdvanceRequest = 0x0040u;
inline constexpr u16 kFlagModeLatch = 0x0080u;
inline constexpr u16 kFlagForceStep = 0x0100u;

inline constexpr u16 kMessageNone = 0xFFFFu;
inline constexpr u16 kChoiceTimerDisabled = 0xFFFFu;
inline constexpr u8 kTextStreamAnimated = 0x20u;
inline constexpr i16 kTextDialogueLineHeight = 14;
inline constexpr i16 kTextGlyphHeight = 12;
inline constexpr i32 kTextChoiceLineHeight = 13;
inline constexpr i16 kScreenWidth = 320;
inline constexpr i32 kScreenHalfHeight = 120;
inline constexpr i16 kStagePaletteY = 480;

// String control opcodes not already named in gfx_ui_ops.
inline constexpr u8 kStringPage = 0x02u;
inline constexpr u8 kStringSe = 0x0Au;
inline constexpr u8 kStringGap = 0x0Bu;
inline constexpr u8 kStringBox = 0x0Cu;
inline constexpr u8 kStringOffset = 0x0Du;
inline constexpr u8 kStringCursor = 0x0Eu;
inline constexpr u8 kStringStyle = 0x0Fu;
inline constexpr u8 kStringStyleAlt = 0x10u;
inline constexpr u8 kStringWait = 0x11u;
inline constexpr u8 kStringChoice = 0x14u;
inline constexpr u8 kStringBoxEnd = 0x16u;
inline constexpr u8 kStringBackspace = 0x90u;
inline constexpr u16 kSndBankArea = 2u;

} // namespace bof3::domain::ui
