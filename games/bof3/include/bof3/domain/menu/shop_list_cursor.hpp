#pragma once

#include <bof3/types.hpp>

namespace bof3::domain::menu {

inline constexpr usize kPanelStride = 0x28u;
inline constexpr usize kPanelActiveOffset = 0x00u;
inline constexpr usize kPanelIdOffset = 0x01u;
inline constexpr usize kPanelModeOffset = 0x02u;
inline constexpr usize kPanelStateOffset = 0x03u;
inline constexpr usize kPanelPosXOffset = 0x04u;
inline constexpr usize kPanelPosYOffset = 0x06u;
inline constexpr usize kPanelScrollOffset = 0x08u;
inline constexpr usize kPanelVarsOffset = 0x08u;
inline constexpr usize kPanelRowsFirstOffset = 0x0Au;
inline constexpr usize kPanelSelCursorOffset = 0x0Au;
inline constexpr usize kPanelRowsCursorOffset = 0x0Bu;
inline constexpr usize kPanelSelSelectedOffset = 0x0Bu;
inline constexpr usize kPanelRowsMarkOffset = 0x0Cu;
inline constexpr usize kPanelFlagsOffset = 0x0Du;

inline constexpr u16 kPadL2 = 0x0001u;
inline constexpr u16 kPadR2 = 0x0002u;
inline constexpr u16 kPadL1 = 0x0004u;
inline constexpr u16 kPadR1 = 0x0008u;
inline constexpr u16 kPadTriangle = 0x0010u;
inline constexpr u16 kPadCircle = 0x0020u;
inline constexpr u16 kPadCross = 0x0040u;
inline constexpr u16 kPadSquare = 0x0080u;
inline constexpr u16 kPadStart = 0x0800u;
inline constexpr u16 kPadUp = 0x1000u;
inline constexpr u16 kPadRight = 0x2000u;
inline constexpr u16 kPadDown = 0x4000u;
inline constexpr u16 kPadLeft = 0x8000u;
inline constexpr u16 kPadDirectional = kPadUp | kPadDown | kPadLeft | kPadRight;
inline constexpr u32 kSeCommonBase = 0x100u;
inline constexpr u8 kShop9MaxRow = 16u;
inline constexpr u8 kShop9PageRows = 9u;
inline constexpr u8 kShop9LastPageFirst = 8u;
inline constexpr u8 kShop9ScrollUp = 0xF0u;
inline constexpr u8 kShop9ScrollDown = 0x10u;

inline void step_shop9_list_cursor(u8* panel1, i32 buttons) noexcept {
    u8 row = panel1[kPanelRowsCursorOffset];
    u8 first = panel1[kPanelRowsFirstOffset];
    if ((buttons & kPadUp) != 0) {
        if (row != 0u) {
            row = static_cast<u8>(row - 1u);
        }
        if (row < first) {
            panel1[kPanelScrollOffset] = kShop9ScrollUp;
        }
    } else if ((buttons & kPadDown) != 0) {
        if (row < kShop9MaxRow) {
            row = static_cast<u8>(row + 1u);
        }
        if (row >= static_cast<u8>(first + kShop9PageRows)) {
            panel1[kPanelScrollOffset] = kShop9ScrollDown;
        }
    } else if ((buttons & kPadL1) != 0) {
        if (first == 0u) {
            row = 0u;
        } else if (first < kShop9PageRows) {
            row = static_cast<u8>(row - first);
            first = 0u;
        } else {
            row = static_cast<u8>(row - kShop9PageRows);
            first = static_cast<u8>(first - kShop9PageRows);
        }
    } else if ((buttons & kPadR1) != 0) {
        if (first == kShop9LastPageFirst) {
            row = kShop9MaxRow;
        } else {
            row = static_cast<u8>(static_cast<u8>(row + kShop9LastPageFirst) - first);
            first = kShop9LastPageFirst;
        }
    }
    panel1[kPanelRowsCursorOffset] = row;
    panel1[kPanelRowsFirstOffset] = first;
}

} // namespace bof3::domain::menu
