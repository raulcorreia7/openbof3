#pragma once

#include <bof3/domain/ui/memory_layout.hpp>

#include <array>
#include <cstring>

namespace bof3::domain::ui {

inline constexpr i32 kHookChoiceSelection = 0xE3;

inline void close_message_panel(u8* msg, u8* panels, OpenTaskFn open_task) {
    msg[kMsgWinSelectionOffset] = 0u;
    open_task(1u, 0u);
    msg[kMsgStepOffset] = static_cast<u8>(msg[kMsgStepOffset] + 1u);
    panels[kPanelTaskStride + kPanelModeOffset] = 2u;
}

inline void open_message_choice(u8* msg, u8* panels, OpenTaskFn open_task) {
    msg[kMsgWinSelectionOffset] = 0u;
    open_task(1u, 0u);
    write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) | kFlagSelection));
    msg[kMsgStepOffset] = static_cast<u8>(msg[kMsgStepOffset] + 1u);
    panels[kPanelTaskStride + kPanelModeOffset] = 1u;
    panels[kPanelStateOffset] = static_cast<u8>(PanelState::Closing);
}

inline void end_message_after_choice(u8* msg, u8* panels) noexcept {
    constexpr auto closed = static_cast<u8>(PanelState::Closed);
    if (panels[kPanelTaskStride + kPanelStateOffset] != closed) {
        return;
    }
    panels[kPanelStateOffset] = closed;
    msg[kMsgStateOffset] = static_cast<u8>(MessageStateKind::End);
    msg[kMsgStepOffset] = 1u;
    write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) | kFlagModeLatch));
}

inline void tick_choice_timer(u8* msg) noexcept {
    const u8 next = static_cast<u8>(msg[kMsgCountOffset] - 1u);
    msg[kMsgCountOffset] = next;
    if (next == 0u) {
        msg[kMsgStateOffset] = static_cast<u8>(MessageStateKind::RunScript);
    }
}

inline void tick_box_end(u8* msg, u8* panels) noexcept {
    const u8 prior = msg[kMsgCountOffset];
    msg[kMsgCountOffset] = static_cast<u8>(prior - 1u);
    if (prior == 0u) {
        msg[kMsgStepOffset] = static_cast<u8>(msg[kMsgStepOffset] + 1u);
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) | kFlagSelection));
        panels[kPanelStateOffset] = static_cast<u8>(panels[kPanelStateOffset] + 1u);
    }
}

[[nodiscard]] inline i32 update_message_layout(u8* msg, const u8* panels, VoidCallback dispatch_state,
                                               VoidCallback dispatch_choice_mode, VoidCallback draw_script) {
    write_at<i16>(msg, kMsgOriginXOffset, static_cast<i16>((read_at<i16>(panels, kPanelPosXOffset) >> 4) + 10));
    write_at<i16>(msg, kMsgOriginYOffset, static_cast<i16>((read_at<i16>(panels, kPanelPosYOffset) >> 4) + 6));
    dispatch_state();
    dispatch_choice_mode();
    if ((read_at<u16>(msg, kMsgFlagsOffset) & kFlagSelection) == 0u) {
        draw_script();
    }
    return ((read_at<u16>(msg, kMsgFlagsOffset) & kFlagConfirm) == 0u) ? 1 : 0;
}

inline void invoke_step_handler(u8* msg, const u8* game_area, HookSelectionFn hook_selection, AreaLoadsFn area_loads,
                                VoidCallback dispatch_step) {
    const i8 hooked = hook_selection(static_cast<i8>(msg[kMsgWinSelectionOffset]), msg[kMsgStepIdOffset],
                                     static_cast<i8>(msg[kMsgWinLastRowOffset]));
    const u8 step_id = msg[kMsgStepIdOffset];
    msg[kMsgWinSelectionOffset] = static_cast<u8>(hooked);
    if (step_id < 0x80u) {
        const u16 area_id = read_at<u16>(game_area, kGameAreaIdOffset);
        const u8* const* loads = area_loads();
        const u8* load = loads[area_id];
        const u8* steps_raw = read_at<const u8*>(load, kAreaLoadStepsOffset);
        VoidCallback fn = nullptr;
        std::memcpy(static_cast<void*>(&fn), steps_raw + (static_cast<usize>(step_id) * sizeof(VoidCallback)),
                    sizeof(fn));
        fn();
    } else {
        dispatch_step();
    }
}

inline void dispatch_answer_step(u8* msg, u8* panels, const u8* game_area, HookSelectionFn hook_selection,
                                 AreaLoadsFn area_loads, VoidCallback dispatch_step) {
    invoke_step_handler(msg, game_area, hook_selection, area_loads, dispatch_step);
    panels[kPanelTaskStride + kPanelStateOffset] = static_cast<u8>(PanelState::Closing);
    if (read_at<u16>(msg, kMsgRequestOffset) != kMessageNone) {
        panels[kPanelStateOffset] = static_cast<u8>(PanelState::Opening);
        msg[kMsgStepOffset] = static_cast<u8>(msg[kMsgStepOffset] + 1u);
    } else {
        msg[kMsgStepOffset] = 7u;
    }
    msg[kMsgPhaseOffset] = 0u;
}

inline void close_choice_after_step(u8* msg, u8* panels, const u8* game_area, HookSelectionFn hook_selection,
                                    AreaLoadsFn area_loads, VoidCallback dispatch_step) {
    invoke_step_handler(msg, game_area, hook_selection, area_loads, dispatch_step);
    msg[kMsgStepOffset] = static_cast<u8>(msg[kMsgStepOffset] + 1u);
    msg[kMsgPhaseOffset] = 0u;
    panels[kPanelTaskStride + kPanelStateOffset] = static_cast<u8>(PanelState::Closing);
}

inline void wait_message_end_input(u8* msg, u8* panels, const u8* pad_states) noexcept {
    const u16 pressed = read_at<u16>(pad_states, kPadPressedOffset);
    const u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    if (pressed != 0u || (flags & (kFlagAdvanceRequest | kFlagModeLatch)) != 0u) {
        panels[kPanelStateOffset] = static_cast<u8>(panels[kPanelStateOffset] + 1u);
        msg[kMsgStepOffset] = static_cast<u8>(msg[kMsgStepOffset] + 1u);
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(flags | kFlagSelection));
    }
}

inline void confirm_message_closed(u8* msg, const u8* panels) noexcept {
    if (panels[kPanelStateOffset] == static_cast<u8>(PanelState::Closed)) {
        write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) | kFlagConfirm));
    }
}

inline void update_message_end(const u8* msg, VoidCallback wait_fn, VoidCallback confirm_fn) {
    const std::array<VoidCallback, 2u> table{wait_fn, confirm_fn};
    table[msg[kMsgStepOffset]]();
}

inline void reset_message(u8* msg, u8* panels, OpenTaskFn open_task) {
    const u8* cursor = read_at<const u8*>(msg, kMsgCursorOffset);
    write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) & kFlagAdvanceRequest));
    msg[kMsgStateOffset] = 0u;
    msg[kMsgStepOffset] = 0u;
    msg[kMsgChoiceModeOffset] = 0u;
    msg[kMsgChoiceStepOffset] = 0u;
    msg[kMsgChoiceBobOffset] = 0u;
    msg[kMsgChoiceBlinkOffset] = 0u;
    write_at<u16>(msg, kMsgChoiceTimerOffset, 0u);

    u8 placement = 0u;
    if (*cursor == kStringBox) {
        write_at<const u8*>(msg, kMsgCursorOffset, cursor + 1);
        placement = cursor[1];
        write_at<const u8*>(msg, kMsgCursorOffset, cursor + 2);
    }
    msg[kMsgPanelPlacementOffset] = placement;
    msg[kMsgCountOffset] = 0u;
    msg[kMsgIndexOffset] = 0u;
    write_at<u16>(msg, kMsgCueCounterOffset, 0u);
    msg[kMsgPhaseOffset] = 0u;
    open_task(0u, 0u);
    panels[kPanelLayerOffset] = 2u;
}

inline void wait_message_input(u8* msg, u16 pad_pressed, const u8* battle_owners, WaitMarkerFn draw_marker) {
    const u16 flags = read_at<u16>(msg, kMsgFlagsOffset);
    if (pad_pressed != 0u || (flags & kFlagAdvanceRequest) != 0u) {
        write_at<u8>(msg, kMsgPhaseOffset, 0u);
        write_at<u8>(msg, kMsgStepOffset, static_cast<u8>(read_at<u8>(msg, kMsgStepOffset) + 1u));
    }
    const auto x = static_cast<i16>(read_at<i16>(msg, kMsgOriginXOffset) + (static_cast<i32>(battle_owners[0]) >> 1) -
                                    kTextDialogueLineHeight);
    const auto y = static_cast<i16>(read_at<u8>(msg, kMsgCueCounterOffset) + read_at<i16>(msg, kMsgTextYOffset) +
                                    kTextGlyphHeight);
    draw_marker(x, y);
}

inline void advance_message_phase_end(u8* msg, VoidCallback start_request) {
    const u8 count = read_at<u8>(msg, kMsgCountOffset);
    write_at<u8>(msg, kMsgCountOffset, static_cast<u8>(count - 1u));
    if (count != 0u) {
        return;
    }
    write_at<u8>(msg, kMsgCountOffset, 1u);
    const auto phase = static_cast<u8>(read_at<u8>(msg, kMsgPhaseOffset) + 1u);
    write_at<u8>(msg, kMsgPhaseOffset, phase);
    if (phase != 7u) {
        return;
    }
    const auto state = static_cast<MessageStateKind>(read_at<u8>(msg, kMsgStateOffset));
    if (state == MessageStateKind::Choice || state == MessageStateKind::ScrollChoice) {
        start_request();
        return;
    }
    write_at<u8>(msg, kMsgStepOffset, 0u);
    write_at<u8>(msg, kMsgStateOffset, static_cast<u8>(MessageStateKind::WaitTimer));
    write_at<u8>(msg, kMsgCountOffset, 8u);
    write_at<u8>(msg, kMsgCueCounterOffset, 0u);
    write_at<u8>(msg, kMsgIndexOffset, 0u);
    write_at<u8>(msg, kMsgPhaseOffset, 0u);
    write_at<u8*>(msg, kMsgEntryOffset, read_at<u8*>(msg, kMsgCursorOffset));
    const auto masked = static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) & ~(kFlagSelection | kFlagRequestPending));
    write_at<u16>(msg, kMsgFlagsOffset, masked);
}

} // namespace bof3::domain::ui
