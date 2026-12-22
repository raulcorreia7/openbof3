#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstring>

namespace bof3::message_flow {

// Fixed offsets in MessageState verified against decomp include/menu/gameui.h and LP64 objdump -dr.
inline constexpr usize kMessageStateByteOffset = 0x00u;
inline constexpr usize kMessageStepByteOffset = 0x01u;
inline constexpr usize kMessageChoiceModeOffset = 0x02u;
inline constexpr usize kMessageFlagsOffset = 0x04u;
inline constexpr usize kMessageCountOffset = 0x06u;
inline constexpr usize kMessageRequestOffset = 0x08u;
inline constexpr usize kMessageWindowStepIdOffset = 0x34u;

// Fixed offsets in MenuPanelTask[0..1] (LP64 stride 0x28, state at +0x03).
inline constexpr usize kPanelTaskStride = 0x28u;
inline constexpr usize kPanelTaskStateOffset = 0x03u;
inline constexpr usize kMessagePanelStateOffset = kPanelTaskStateOffset;
inline constexpr usize kChoicePanelStateOffset = kPanelTaskStride + kPanelTaskStateOffset;

inline constexpr u8 kPanelStateOpen = 2u;
inline constexpr u8 kPanelStateClosed = 4u;
inline constexpr u16 kFrontendFlagSelection = 0x0004u;
inline constexpr u16 kFrontendFlagModeLatch = 0x0080u;
inline constexpr u16 kMessageNone = 0xFFFFu;
inline constexpr u8 kMessageRestartCount = 0x10u;
inline constexpr u8 kMessageStepIdBase = 0x80u;

inline constexpr usize kChoiceModeHandlerCount = 6u;
inline constexpr usize kStepHandlerCount = 16u;
inline constexpr usize kChoiceStateStepHandlerCount = 8u;
inline constexpr usize kScrollStateStepHandlerCount = 6u;
inline constexpr usize kBoxEndStepHandlerCount = 2u;

using CallbackFn = void (*)(void);

[[nodiscard]] inline u16 ReadU16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void WriteU16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

// Snapshots the selected entry before invoking it (safe against handler-table mutation).
template <usize N> inline void DispatchFromTable(const std::array<CallbackFn, N>& handlers, isize index) {
    const CallbackFn fn = handlers[static_cast<usize>(index)];
    fn();
}

inline void DispatchChoiceMode(const std::array<CallbackFn, kChoiceModeHandlerCount>& handlers,
                               const u8* message_state) {
    DispatchFromTable(handlers, static_cast<isize>(message_state[kMessageChoiceModeOffset]));
}

inline void DispatchStep(const std::array<CallbackFn, kStepHandlerCount>& handlers, const u8* message_state) {
    const auto index = static_cast<isize>(static_cast<i32>(message_state[kMessageWindowStepIdOffset]) -
                                          static_cast<i32>(kMessageStepIdBase));
    DispatchFromTable(handlers, index);
}

inline void RunChoice(const std::array<CallbackFn, kChoiceStateStepHandlerCount>& handlers, const u8* message_state) {
    DispatchFromTable(handlers, static_cast<isize>(message_state[kMessageStepByteOffset]));
}

inline void RunScrollChoice(const std::array<CallbackFn, kScrollStateStepHandlerCount>& handlers,
                            const u8* message_state) {
    DispatchFromTable(handlers, static_cast<isize>(message_state[kMessageStepByteOffset]));
}

inline void RunBoxEnd(CallbackFn tick_box_end, CallbackFn confirm_when_closed, const u8* message_state) {
    const std::array<CallbackFn, kBoxEndStepHandlerCount> handlers{tick_box_end, confirm_when_closed};
    DispatchFromTable(handlers, static_cast<isize>(message_state[kMessageStepByteOffset]));
}

// Steps message_state.step once the choice panel task reaches state 2 (open).
inline void WaitChoiceOpen(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kChoicePanelStateOffset] == kPanelStateOpen) {
        message_state[kMessageStepByteOffset] = static_cast<u8>(message_state[kMessageStepByteOffset] + 1u);
    }
}

// Steps message_state.step once the choice panel is open (2) and the message panel is closed (4).
inline void WaitChoiceReady(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kChoicePanelStateOffset] == kPanelStateOpen &&
        panel_tasks[kMessagePanelStateOffset] == kPanelStateClosed) {
        message_state[kMessageStepByteOffset] = static_cast<u8>(message_state[kMessageStepByteOffset] + 1u);
    }
}

// Once the choice panel is closed (4), finishes the message if no request is pending, else steps on.
inline void WaitChoiceClosed(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kChoicePanelStateOffset] != kPanelStateClosed) {
        return;
    }
    if (ReadU16(message_state + kMessageRequestOffset) == kMessageNone) {
        message_state[kMessageStateByteOffset] = 2u;
        message_state[kMessageStepByteOffset] = 0u;
        const u16 flags = static_cast<u16>(ReadU16(message_state + kMessageFlagsOffset) | kFrontendFlagModeLatch);
        WriteU16(message_state + kMessageFlagsOffset, flags);
        return;
    }
    message_state[kMessageStepByteOffset] = static_cast<u8>(message_state[kMessageStepByteOffset] + 1u);
}

// When message panel is open (2), resets count to 0x10, calls start_request, then toggles selection flag.
inline void RestartRequest(const u8* panel_tasks, u8* message_state, CallbackFn start_request) {
    if (panel_tasks[kMessagePanelStateOffset] != kPanelStateOpen) {
        return;
    }
    message_state[kMessageCountOffset] = kMessageRestartCount;
    start_request();
    const u16 flags = static_cast<u16>(ReadU16(message_state + kMessageFlagsOffset) ^ kFrontendFlagSelection);
    WriteU16(message_state + kMessageFlagsOffset, flags);
}

// When message panel is open (2), clears step and toggles the selection flag.
inline void ToggleChoiceWindow(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kMessagePanelStateOffset] != kPanelStateOpen) {
        return;
    }
    message_state[kMessageStepByteOffset] = 0u;
    const u16 flags = static_cast<u16>(ReadU16(message_state + kMessageFlagsOffset) ^ kFrontendFlagSelection);
    WriteU16(message_state + kMessageFlagsOffset, flags);
}

} // namespace bof3::message_flow
