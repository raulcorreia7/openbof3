#pragma once

#include <bof3/domain/ui/memory_layout.hpp>

namespace bof3::domain::ui {

inline constexpr i16 kPanelStepX = 32;
inline constexpr i16 kPanelStepY = 16;
inline constexpr i16 kPanelFloorX = -170;
inline constexpr i16 kPanelHiddenY = -20;
inline constexpr i16 kPanelLeftClamp = 152;

inline void advance_panel_coord(u8* panel, usize field_offset, i16 step, i16 limit) noexcept {
    const auto next = static_cast<i16>(read_at<i16>(panel, field_offset) + step);
    write_at<i16>(panel, field_offset, next);
    if (next >= limit + 1) {
        write_at<i16>(panel, field_offset, limit);
        panel[kPanelStateOffset] = 0u;
    }
}

inline void retreat_panel_coord(u8* panel, usize field_offset, i16 step, i16 limit) noexcept {
    const auto next = static_cast<i16>(read_at<i16>(panel, field_offset) - step);
    write_at<i16>(panel, field_offset, next);
    if (next < limit) {
        write_at<i16>(panel, field_offset, limit);
        panel[kPanelStateOffset] = 0u;
    }
}

inline void slide_panel_left(u8* panel) noexcept {
    retreat_panel_coord(panel, kPanelPosXOffset, kPanelStepX, kPanelLeftClamp);
}

} // namespace bof3::domain::ui
