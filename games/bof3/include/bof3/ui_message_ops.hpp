#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace bof3::ui_message_ops {

// Fixed LP64 offsets verified against decomp include/menu/gameui.h and `objdump -dr`.
inline constexpr std::size_t kMessageStateOffset = 0x00u;
inline constexpr std::size_t kMessageStepOffset = 0x01u;
inline constexpr std::size_t kMessageChoiceModeOffset = 0x02u;
inline constexpr std::size_t kMessageChoiceStepOffset = 0x03u;
inline constexpr std::size_t kMessageFlagsOffset = 0x04u;
inline constexpr std::size_t kMessageCountOffset = 0x06u;
inline constexpr std::size_t kMessageRequestOffset = 0x08u;
inline constexpr std::size_t kMessageChoiceTimerOffset = 0x0Au;
inline constexpr std::size_t kMessageCursorOffset = 0x18u;
inline constexpr std::size_t kMessagePhaseOffset = 0x28u;
inline constexpr std::size_t kMessageIndexOffset = 0x29u;
inline constexpr std::size_t kMessageChoiceBobOffset = 0x2Au;
inline constexpr std::size_t kMessageChoiceBlinkOffset = 0x2Bu;
inline constexpr std::size_t kMessageOriginXOffset = 0x30u;
inline constexpr std::size_t kMessageOriginYOffset = 0x32u;
inline constexpr std::size_t kMessageStepIdOffset = 0x34u;
inline constexpr std::size_t kMessageLastRowOffset = 0x36u;
inline constexpr std::size_t kMessageSelectionIndexOffset = 0x37u;
inline constexpr std::size_t kMessageCueCounterOffset = 0x38u;
inline constexpr std::size_t kMessagePanelPlacementOffset = 0x3Eu;

// MenuPanelTask[0..1] (LP64 stride 0x28).
inline constexpr std::size_t kPanelTaskStride = 0x28u;
inline constexpr std::size_t kPanelModeOffset = 0x02u;
inline constexpr std::size_t kPanelStateOffset = 0x03u;
inline constexpr std::size_t kPanelPosXOffset = 0x04u;
inline constexpr std::size_t kPanelPosYOffset = 0x06u;
inline constexpr std::size_t kPanelLayerOffset = 0x0Fu;

// PadState[0].pressed (u16 at +0x04) and GameAreaState.area_id (u16 at +0x00).
inline constexpr std::size_t kPadPressedOffset = 0x04u;
inline constexpr std::size_t kGameAreaIdOffset = 0x00u;
inline constexpr std::size_t kAreaLoadStepsOffset = 0x68u;

inline constexpr u16 kFrontendFlagConfirm = 0x0002u;
inline constexpr u16 kFrontendFlagSelection = 0x0004u;
inline constexpr u16 kFrontendFlagAdvanceRequest = 0x0040u;
inline constexpr u16 kFrontendFlagModeLatch = 0x0080u;
inline constexpr u16 kMessageNone = 0xFFFFu;
inline constexpr u8 kStringBox = 0x0Cu;
inline constexpr u8 kPanelStateClosed = 4u;
inline constexpr i32 kHookChoiceSelection = 0xE3;

using CallbackFn = void (*)(void);
using OpenTaskFn = void (*)(u32 panel_index, u32 mode);
using HookSelectionFn = i8 (*)(i8 selection, u8 step_id, i8 last_row);
using AreaLoadsFn = u8* const* (*)(void);

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

[[nodiscard]] inline i16 read_i16(const u8* ptr) noexcept {
    i16 value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_i16(u8* ptr, i16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

[[nodiscard]] inline u8* read_ptr(const u8* ptr) noexcept {
    u8* value = nullptr;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_ptr(u8* ptr, u8* value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

// UI_MessageClosePanel: clears selection, opens task 1, sets its mode to 2, and increments step.
inline void close_panel(u8* msg, u8* panels, OpenTaskFn open_task) {
    msg[kMessageSelectionIndexOffset] = 0u;
    open_task(1u, 0u);
    msg[kMessageStepOffset] = static_cast<u8>(msg[kMessageStepOffset] + 1u);
    panels[kPanelTaskStride + kPanelModeOffset] = 2u;
}

// UI_MessageOpenChoice: clears selection, opens task 1, sets mode 1, closes panel 0 to state 3, latches flag.
inline void open_choice(u8* msg, u8* panels, OpenTaskFn open_task) {
    msg[kMessageSelectionIndexOffset] = 0u;
    open_task(1u, 0u);
    write_u16(msg + kMessageFlagsOffset, static_cast<u16>(read_u16(msg + kMessageFlagsOffset) | kFrontendFlagSelection));
    msg[kMessageStepOffset] = static_cast<u8>(msg[kMessageStepOffset] + 1u);
    panels[kPanelTaskStride + kPanelModeOffset] = 1u;
    panels[kPanelStateOffset] = 3u;
}

// UI_MessageEndAfterChoice: when choice panel is closed, closes message panel and enters end confirm state.
inline void end_after_choice(u8* msg, u8* panels) noexcept {
    if (panels[kPanelTaskStride + kPanelStateOffset] != kPanelStateClosed) {
        return;
    }
    panels[kPanelStateOffset] = kPanelStateClosed;
    msg[kMessageStateOffset] = 2u;
    msg[kMessageStepOffset] = 1u;
    write_u16(msg + kMessageFlagsOffset, static_cast<u16>(read_u16(msg + kMessageFlagsOffset) | kFrontendFlagModeLatch));
}

// UI_MessageNextChoice: steps bob offset down by 2 until -2, then increments choice_step.
inline void next_choice(u8* msg) noexcept {
    const auto value = static_cast<i8>(msg[kMessageChoiceBobOffset]);
    if (value == static_cast<i8>(-2)) {
        msg[kMessageChoiceStepOffset] = static_cast<u8>(msg[kMessageChoiceStepOffset] + 1u);
    } else {
        msg[kMessageChoiceBobOffset] = static_cast<u8>(value - 2);
    }
}

// UI_MessagePrevChoice: steps bob offset up by 2 until 2, then decrements choice_step.
inline void prev_choice(u8* msg) noexcept {
    const auto value = static_cast<i8>(msg[kMessageChoiceBobOffset]);
    if (value == 2) {
        msg[kMessageChoiceStepOffset] = static_cast<u8>(msg[kMessageChoiceStepOffset] - 1u);
    } else {
        msg[kMessageChoiceBobOffset] = static_cast<u8>(value + 2);
    }
}

// UI_MessageTickChoiceTimer: decrements count and clears state byte when it hits zero.
inline void tick_choice_timer(u8* msg) noexcept {
    const u8 next = static_cast<u8>(msg[kMessageCountOffset] - 1u);
    msg[kMessageCountOffset] = next;
    if (next == 0u) {
        msg[kMessageStateOffset] = 0u;
    }
}

// UI_MessageTickBoxEnd: decrements count; if prior count was zero, advances step/panel 0 and sets selection flag.
inline void tick_box_end(u8* msg, u8* panels) noexcept {
    const u8 prior = msg[kMessageCountOffset];
    msg[kMessageCountOffset] = static_cast<u8>(prior - 1u);
    if (prior == 0u) {
        msg[kMessageStepOffset] = static_cast<u8>(msg[kMessageStepOffset] + 1u);
        write_u16(msg + kMessageFlagsOffset,
                  static_cast<u16>(read_u16(msg + kMessageFlagsOffset) | kFrontendFlagSelection));
        panels[kPanelStateOffset] = static_cast<u8>(panels[kPanelStateOffset] + 1u);
    }
}

// UI_MessageUpdateChoice: invokes step handler, decrements choice_timer unless 0xFFFF, clears choice_mode on 0.
inline void update_choice(u8* msg, CallbackFn next_fn, CallbackFn prev_fn) {
    const std::array<CallbackFn, 2u> table{next_fn, prev_fn};
    table[msg[kMessageChoiceStepOffset]]();
    const u16 timer = read_u16(msg + kMessageChoiceTimerOffset);
    if (timer != 0xFFFFu) {
        const u16 next_timer = static_cast<u16>(timer - 1u);
        write_u16(msg + kMessageChoiceTimerOffset, next_timer);
        if (next_timer == 0u) {
            msg[kMessageChoiceModeOffset] = 0u;
        }
    }
}

// UI_MessageUpdateLayout: updates origin from panel 0 pos, dispatches state/choice/draw, returns confirm==0.
[[nodiscard]] inline i32 update_layout(u8* msg, const u8* panels, CallbackFn dispatch_state,
                                       CallbackFn dispatch_choice_mode, CallbackFn draw_script) {
    write_i16(msg + kMessageOriginXOffset, static_cast<i16>((read_i16(panels + kPanelPosXOffset) >> 4) + 10));
    write_i16(msg + kMessageOriginYOffset, static_cast<i16>((read_i16(panels + kPanelPosYOffset) >> 4) + 6));
    dispatch_state();
    dispatch_choice_mode();
    if ((read_u16(msg + kMessageFlagsOffset) & kFrontendFlagSelection) == 0u) {
        draw_script();
    }
    return ((read_u16(msg + kMessageFlagsOffset) & kFrontendFlagConfirm) == 0u) ? 1 : 0;
}

// Invokes the selected area load step callback (id < 0x80) or UI_MessageDispatchStep (id >= 0x80).
inline void invoke_step_handler(u8* msg, const u8* game_area, HookSelectionFn hook_selection, AreaLoadsFn area_loads,
                                CallbackFn dispatch_step) {
    const i8 hooked = hook_selection(static_cast<i8>(msg[kMessageSelectionIndexOffset]), msg[kMessageStepIdOffset],
                                     static_cast<i8>(msg[kMessageLastRowOffset]));
    const u8 step_id = msg[kMessageStepIdOffset];
    msg[kMessageSelectionIndexOffset] = static_cast<u8>(hooked);
    if (step_id < 0x80u) {
        const u16 area_id = read_u16(game_area + kGameAreaIdOffset);
        const u8* const* loads = area_loads();
        const u8* load = loads[area_id];
        const u8* steps_raw = read_ptr(load + kAreaLoadStepsOffset);
        CallbackFn fn = nullptr;
        std::memcpy(&fn, steps_raw + (static_cast<std::size_t>(step_id) * sizeof(CallbackFn)), sizeof(fn));
        fn();
    } else {
        dispatch_step();
    }
}

// UI_MessageDispatchAnswerStep: invokes step handler, closes panel 1 to 3, advances or jumps to step 7, clears phase.
inline void dispatch_answer_step(u8* msg, u8* panels, const u8* game_area, HookSelectionFn hook_selection,
                                 AreaLoadsFn area_loads, CallbackFn dispatch_step) {
    invoke_step_handler(msg, game_area, hook_selection, area_loads, dispatch_step);
    panels[kPanelTaskStride + kPanelStateOffset] = 3u;
    if (read_u16(msg + kMessageRequestOffset) != kMessageNone) {
        panels[kPanelStateOffset] = 1u;
        msg[kMessageStepOffset] = static_cast<u8>(msg[kMessageStepOffset] + 1u);
    } else {
        msg[kMessageStepOffset] = 7u;
    }
    msg[kMessagePhaseOffset] = 0u;
}

// UI_MessageUpdateStepCloseChoice: invokes step handler, clears phase, closes panel 1 to 3, increments step.
inline void update_step_close_choice(u8* msg, u8* panels, const u8* game_area, HookSelectionFn hook_selection,
                                     AreaLoadsFn area_loads, CallbackFn dispatch_step) {
    invoke_step_handler(msg, game_area, hook_selection, area_loads, dispatch_step);
    msg[kMessageStepOffset] = static_cast<u8>(msg[kMessageStepOffset] + 1u);
    msg[kMessagePhaseOffset] = 0u;
    panels[kPanelTaskStride + kPanelStateOffset] = 3u;
}

// UI_MessageWaitEndInput: advances step/panel 0 and sets selection flag on pad press or advance/latch request.
inline void wait_end_input(u8* msg, u8* panels, const u8* pad_states) noexcept {
    const u16 pressed = read_u16(pad_states + kPadPressedOffset);
    const u16 flags = read_u16(msg + kMessageFlagsOffset);
    if (pressed != 0u || (flags & (kFrontendFlagAdvanceRequest | kFrontendFlagModeLatch)) != 0u) {
        panels[kPanelStateOffset] = static_cast<u8>(panels[kPanelStateOffset] + 1u);
        msg[kMessageStepOffset] = static_cast<u8>(msg[kMessageStepOffset] + 1u);
        write_u16(msg + kMessageFlagsOffset, static_cast<u16>(flags | kFrontendFlagSelection));
    }
}

// UI_MessageConfirmWhenClosed: sets confirm flag once panel 0 reaches closed state (4).
inline void confirm_when_closed(u8* msg, const u8* panels) noexcept {
    if (panels[kPanelStateOffset] == kPanelStateClosed) {
        write_u16(msg + kMessageFlagsOffset,
                  static_cast<u16>(read_u16(msg + kMessageFlagsOffset) | kFrontendFlagConfirm));
    }
}

// UI_MessageUpdateEnd: dispatches wait_end_input (0) or confirm_when_closed (1) by message step.
inline void update_end(const u8* msg, CallbackFn wait_fn, CallbackFn confirm_fn) {
    const std::array<CallbackFn, 2u> table{wait_fn, confirm_fn};
    table[msg[kMessageStepOffset]]();
}

// UI_MessageReset: clears message state while preserving advance flag, consumes optional STRING_BOX byte, opens task 0.
inline void reset_message(u8* msg, u8* panels, OpenTaskFn open_task) {
    u8* cursor = read_ptr(msg + kMessageCursorOffset);
    write_u16(msg + kMessageFlagsOffset,
              static_cast<u16>(read_u16(msg + kMessageFlagsOffset) & kFrontendFlagAdvanceRequest));
    msg[kMessageStateOffset] = 0u;
    msg[kMessageStepOffset] = 0u;
    msg[kMessageChoiceModeOffset] = 0u;
    msg[kMessageChoiceStepOffset] = 0u;
    msg[kMessageChoiceBobOffset] = 0u;
    msg[kMessageChoiceBlinkOffset] = 0u;
    write_u16(msg + kMessageChoiceTimerOffset, 0u);

    u8 placement = 0u;
    if (*cursor == kStringBox) {
        write_ptr(msg + kMessageCursorOffset, cursor + 1);
        placement = cursor[1];
        write_ptr(msg + kMessageCursorOffset, cursor + 2);
    }
    msg[kMessagePanelPlacementOffset] = placement;
    msg[kMessageCountOffset] = 0u;
    msg[kMessageIndexOffset] = 0u;
    write_u16(msg + kMessageCueCounterOffset, 0u);
    msg[kMessagePhaseOffset] = 0u;
    open_task(0u, 0u);
    panels[kPanelLayerOffset] = 2u;
}

} // namespace bof3::ui_message_ops
