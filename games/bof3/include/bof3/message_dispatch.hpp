#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>

namespace bof3::message {

// Fixed offsets in MessageState verified against decomp include/menu/gameui.h and LP64 objdump -dr.
inline constexpr usize kMessageStateByteOffset = 0x00u;
inline constexpr usize kMessageRequestOffset = 0x08u;
inline constexpr usize kMessageEntryOffset = 0x10u;
inline constexpr usize kMessageCursorOffset = 0x18u;

// First MenuPanelTask slot byte offset for MenuPanelTask.state (no pointers precede it).
inline constexpr usize kPanelTaskStateOffset = 0x03u;
inline constexpr u8 kPanelTaskOpenState = 2u;
inline constexpr u8 kMessageStateRunScript = 0u;
inline constexpr usize kMessageStepHandlerCount = 8u;

using CallbackFn = void (*)(void);
using GetTextFn = u8* (*)(u32 resource_id);

// Resolves the requested message resource (low 16 bits), writes entry, cursor and request, then resets.
inline void request_message(u8* message_state, i32 request_id, GetTextFn get_text, CallbackFn reset) {
    u8* handle = get_text(static_cast<u32>(request_id) & 0xFFFFu);
    auto** entry = reinterpret_cast<u8**>(message_state + kMessageEntryOffset);
    auto** cursor = reinterpret_cast<u8**>(message_state + kMessageCursorOffset);
    auto* request = reinterpret_cast<u16*>(message_state + kMessageRequestOffset);
    *entry = handle;
    *cursor = handle;
    *request = static_cast<u16>(static_cast<u32>(request_id) & 0xFFFFu);
    reset();
}

// Returns message state to MESSAGE_STATE_RUN_SCRIPT (0) once panel task 0 reaches state 2.
inline void resume_script(const u8* panel_tasks, u8* message_state) noexcept {
    if (panel_tasks[kPanelTaskStateOffset] == kPanelTaskOpenState) {
        message_state[kMessageStateByteOffset] = kMessageStateRunScript;
    }
}

// Snapshots the selected entry before invoking it (safe against handler-table mutation).
inline void dispatch_state(const std::array<CallbackFn, kMessageStepHandlerCount>& handlers, const u8* message_state) {
    const CallbackFn fn = handlers[message_state[kMessageStateByteOffset]];
    fn();
}

// Dispatches scenario_handlers[scenario_id][handler_index & 0xFF].
inline void run_scenario(CallbackFn* const* scenario_handlers, i8 scenario_id, i32 handler_index) {
    const auto idx = static_cast<usize>(static_cast<u32>(handler_index) & 0xFFu);
    const auto raw_scen = static_cast<u8>(scenario_id);
    const auto scen_idx = (raw_scen >= 0x80u) ? (static_cast<isize>(raw_scen) - 256) : static_cast<isize>(raw_scen);
    scenario_handlers[scen_idx][idx]();
}

} // namespace bof3::message
