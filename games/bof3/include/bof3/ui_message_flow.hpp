#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstring>

namespace bof3::message_flow {

// Fixed offsets in MessageState verified against decomp include/menu/gameui.h and LP64 objdump -dr.
inline constexpr std::size_t kMessageStateByteOffset = 0x00u;
inline constexpr std::size_t kMessageStepByteOffset = 0x01u;
inline constexpr std::size_t kMessageChoiceModeOffset = 0x02u;
inline constexpr std::size_t kMessageFlagsOffset = 0x04u;
inline constexpr std::size_t kMessageCountOffset = 0x06u;
inline constexpr std::size_t kMessageRequestOffset = 0x08u;
inline constexpr std::size_t kMessageWindowStepIdOffset = 0x34u;

// Fixed offsets in MenuPanelTask[0..1] (LP64 stride 0x28, state at +0x03).
inline constexpr std::size_t kPanelTaskStride = 0x28u;
inline constexpr std::size_t kPanelTaskStateOffset = 0x03u;
inline constexpr std::size_t kMessagePanelStateOffset = kPanelTaskStateOffset;
inline constexpr std::size_t kChoicePanelStateOffset = kPanelTaskStride + kPanelTaskStateOffset;

inline constexpr u8 kPanelStateOpen = 2u;
inline constexpr u8 kPanelStateClosed = 4u;
inline constexpr u16 kFrontendFlagSelection = 0x0004u;
inline constexpr u16 kFrontendFlagModeLatch = 0x0080u;
inline constexpr u16 kMessageNone = 0xFFFFu;
inline constexpr u8 kMessageRestartCount = 0x10u;
inline constexpr u8 kMessageStepIdBase = 0x80u;

inline constexpr std::size_t kChoiceModeHandlerCount = 6u;
inline constexpr std::size_t kStepHandlerCount = 16u;
inline constexpr std::size_t kChoiceStateStepHandlerCount = 8u;
inline constexpr std::size_t kScrollStateStepHandlerCount = 6u;
inline constexpr std::size_t kBoxEndStepHandlerCount = 2u;

using CallbackFn = void (*)(void);

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

// Snapshots a fixed-size handler table to the stack before invoking the selected entry.
template <std::size_t N>
inline void dispatch_from_table(const std::array<CallbackFn, N>& handlers, std::ptrdiff_t index) {
    const std::array<CallbackFn, N> local = handlers;
    local[static_cast<std::size_t>(index)]();
}

inline void dispatch_choice_mode(const std::array<CallbackFn, kChoiceModeHandlerCount>& handlers,
                                 const u8* message_state) {
    dispatch_from_table(handlers, static_cast<std::ptrdiff_t>(message_state[kMessageChoiceModeOffset]));
}

inline void dispatch_step(const std::array<CallbackFn, kStepHandlerCount>& handlers, const u8* message_state) {
    const auto index = static_cast<std::ptrdiff_t>(static_cast<i32>(message_state[kMessageWindowStepIdOffset]) -
                                                   static_cast<i32>(kMessageStepIdBase));
    dispatch_from_table(handlers, index);
}

inline void run_choice(const std::array<CallbackFn, kChoiceStateStepHandlerCount>& handlers, const u8* message_state) {
    dispatch_from_table(handlers, static_cast<std::ptrdiff_t>(message_state[kMessageStepByteOffset]));
}

inline void run_scroll_choice(const std::array<CallbackFn, kScrollStateStepHandlerCount>& handlers,
                              const u8* message_state) {
    dispatch_from_table(handlers, static_cast<std::ptrdiff_t>(message_state[kMessageStepByteOffset]));
}

inline void run_box_end(CallbackFn tick_box_end, CallbackFn confirm_when_closed, const u8* message_state) {
    const std::array<CallbackFn, kBoxEndStepHandlerCount> handlers{tick_box_end, confirm_when_closed};
    dispatch_from_table(handlers, static_cast<std::ptrdiff_t>(message_state[kMessageStepByteOffset]));
}

// Steps message_state.step once the choice panel task reaches state 2 (open).
inline void wait_choice_open(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kChoicePanelStateOffset] == kPanelStateOpen) {
        message_state[kMessageStepByteOffset] = static_cast<u8>(message_state[kMessageStepByteOffset] + 1u);
    }
}

// Steps message_state.step once the choice panel is open (2) and the message panel is closed (4).
inline void wait_choice_ready(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kChoicePanelStateOffset] == kPanelStateOpen &&
        panel_tasks[kMessagePanelStateOffset] == kPanelStateClosed) {
        message_state[kMessageStepByteOffset] = static_cast<u8>(message_state[kMessageStepByteOffset] + 1u);
    }
}

// Once the choice panel is closed (4), finishes the message if no request is pending, else steps on.
inline void wait_choice_closed(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kChoicePanelStateOffset] != kPanelStateClosed) {
        return;
    }
    if (read_u16(message_state + kMessageRequestOffset) == kMessageNone) {
        message_state[kMessageStateByteOffset] = 2u;
        message_state[kMessageStepByteOffset] = 0u;
        const u16 flags = static_cast<u16>(read_u16(message_state + kMessageFlagsOffset) | kFrontendFlagModeLatch);
        write_u16(message_state + kMessageFlagsOffset, flags);
        return;
    }
    message_state[kMessageStepByteOffset] = static_cast<u8>(message_state[kMessageStepByteOffset] + 1u);
}

// When message panel is open (2), resets count to 0x10, calls start_request, then toggles selection flag.
inline void restart_request(const u8* panel_tasks, u8* message_state, CallbackFn start_request) {
    if (panel_tasks[kMessagePanelStateOffset] != kPanelStateOpen) {
        return;
    }
    message_state[kMessageCountOffset] = kMessageRestartCount;
    start_request();
    const u16 flags = static_cast<u16>(read_u16(message_state + kMessageFlagsOffset) ^ kFrontendFlagSelection);
    write_u16(message_state + kMessageFlagsOffset, flags);
}

// When message panel is open (2), clears step and toggles the selection flag.
inline void toggle_choice_window(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kMessagePanelStateOffset] != kPanelStateOpen) {
        return;
    }
    message_state[kMessageStepByteOffset] = 0u;
    const u16 flags = static_cast<u16>(read_u16(message_state + kMessageFlagsOffset) ^ kFrontendFlagSelection);
    write_u16(message_state + kMessageFlagsOffset, flags);
}

} // namespace bof3::message_flow
