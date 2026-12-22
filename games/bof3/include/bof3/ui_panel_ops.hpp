#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::ui_panel_ops {

// Verified LP64 offsets for MenuPanelTask, MessageState, SaveData, and SysThread.
inline constexpr usize kMenuPanelModeOffset = 0x02u;
inline constexpr usize kMenuPanelStateOffset = 0x03u;
inline constexpr usize kMenuPanelPosXOffset = 0x04u;
inline constexpr usize kMenuPanelPosYOffset = 0x06u;

inline constexpr i16 kMenuPanelStepX = 32;
inline constexpr i16 kMenuPanelFloorX = -170;
inline constexpr i16 kMenuPanelOpenX = 80;

inline constexpr usize kMsgStateOffset = 0x00u;
inline constexpr usize kMsgStepOffset = 0x01u;
inline constexpr usize kMsgCountOffset = 0x06u;
inline constexpr usize kMsgRequestOffset = 0x08u;
inline constexpr usize kMsgEntryOffset = 0x10u;
inline constexpr usize kMsgCursorOffset = 0x18u;
inline constexpr usize kMsgIndexOffset = 0x29u;

inline constexpr usize kSaveSceneEventModeOffset = 0x13u;
inline constexpr usize kSaveSceneEventStepOffset = 0x14u;
inline constexpr usize kSaveSceneEventSelectionOffset = 0x15u;
inline constexpr usize kSaveEmiLoadedCharOffset = 0x74Cu;

inline constexpr usize kSysThreadStride = 0x90u;
inline constexpr usize kSysThreadStateOffset = 0x00u;
inline constexpr usize kWindowEffectThreadIndex = 2u;

inline constexpr u32 kSlusLoadAddress = 0x80010000u;
inline constexpr i32 kAreaMessageRequest = 0xD8;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u8 kSceneEventNone = 0u;
inline constexpr u16 kAreaWalkBusyAll = 0x0007u;
inline constexpr i32 kEmiSlotSisyou = 0x267;
inline constexpr i32 kEmiFamilyPlayer = 0;
inline constexpr u8 kEmiLoadedIndexMask = 0x7Fu;

enum class MasterMenuStep : i8 {
    Load = 0,
    Init = 1,
    Run = 2,
    ReloadParty = 3,
    WaitExit = 4,
    WaitScene = 5,
};

using VoidFn = void (*)();
using IntFn = void (*)(i32);
using LoadFamilyFn = void (*)(i32, i32);
using ReadyFn = i32 (*)();
using CursorDrawFn = void (*)(u16, u16, i32);
using PanelFn = void (*)(u8*);
using HostPtrFn = void* (*)(u32);

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, static_cast<const void*>(&value), sizeof(value));
}

[[nodiscard]] inline bool window_effect_busy(const u8* sys_threads) noexcept {
    const usize offset = kWindowEffectThreadIndex * kSysThreadStride + kSysThreadStateOffset;
    return read_at<u16>(sys_threads, offset) != 0u;
}

inline void wait_window_effect(u8 wait_steps, const u8* sys_threads, IntFn thread_wait, VoidFn update_frame) {
    do {
        thread_wait(1);
        if (!window_effect_busy(sys_threads) && wait_steps == 0u) {
            thread_wait(1);
            break;
        }
        update_frame();
    } while (window_effect_busy(sys_threads));
}

inline void panel_update_mode(const u8* panel, const VoidFn* mode_handlers) {
    const u8 mode = read_at<u8>(panel, kMenuPanelModeOffset);
    mode_handlers[mode]();
}

inline void panel_update_menu(u8* panel, const VoidFn* step_handlers, PanelFn draw_item_list) {
    const u8 state = read_at<u8>(panel, kMenuPanelStateOffset);
    step_handlers[state]();
    draw_item_list(panel);
}

inline void panel_slide_out_menu(u8* panel) noexcept {
    i16 next = static_cast<i16>(read_at<i16>(panel, kMenuPanelPosXOffset) - kMenuPanelStepX);
    if (next < kMenuPanelFloorX) {
        next = kMenuPanelFloorX;
        write_at<u8>(panel, kMenuPanelStateOffset, 0u);
    }
    write_at<i16>(panel, kMenuPanelPosXOffset, next);
}

inline void panel_slide_in_menu(u8* panel) noexcept {
    i16 next = static_cast<i16>(read_at<i16>(panel, kMenuPanelPosXOffset) + kMenuPanelStepX);
    if (next >= kMenuPanelOpenX + 1) {
        next = kMenuPanelOpenX;
        write_at<u8>(panel, kMenuPanelStateOffset, 0u);
    }
    write_at<i16>(panel, kMenuPanelPosXOffset, next);
}

inline void panel_draw_cursor(const u8* panel, CursorDrawFn draw_cursor) {
    const u16 x = read_at<u16>(panel, kMenuPanelPosXOffset);
    const u16 y = read_at<u16>(panel, kMenuPanelPosYOffset);
    draw_cursor(x, y, 0);
}

inline void message_start_area(u8* msg_state, i32 message_index, HostPtrFn host_ptr, VoidFn reset_message) {
    const i32 slot = static_cast<i16>(message_index);
    const u32 table_addr = static_cast<u32>(static_cast<i32>(kSlusLoadAddress) + slot * 2);
    const u16 rel = *static_cast<const u16*>(host_ptr(table_addr));
    void* entry = host_ptr(kSlusLoadAddress + rel);
    write_at<void*>(msg_state, kMsgEntryOffset, entry);
    write_at<void*>(msg_state, kMsgCursorOffset, entry);
    reset_message();
    write_at<i16>(msg_state, kMsgRequestOffset, static_cast<i16>(message_index));
}

inline void message_start_request(u8* msg_state, HostPtrFn host_ptr) {
    const i16 request = read_at<i16>(msg_state, kMsgRequestOffset);
    const u32 table_addr = static_cast<u32>(static_cast<i32>(kSlusLoadAddress) + request * 2);
    const u16 rel = *static_cast<const u16*>(host_ptr(table_addr));
    void* entry = host_ptr(kSlusLoadAddress + rel);
    write_at<u8>(msg_state, kMsgCountOffset, 8u);
    write_at<u8>(msg_state, kMsgStateOffset, 1u);
    write_at<u8>(msg_state, kMsgIndexOffset, 0u);
    write_at<u8>(msg_state, kMsgStepOffset, 0u);
    write_at<void*>(msg_state, kMsgEntryOffset, entry);
    write_at<void*>(msg_state, kMsgCursorOffset, entry);
}

inline void message_run_area(u8* save_data, u8& game_request, VoidFn set_script_active, VoidFn clear_script_active,
                             IntFn start_area_message) {
    const i8 step = read_at<i8>(save_data, kSaveSceneEventStepOffset);
    if (step == 0) {
        set_script_active();
        start_area_message(kAreaMessageRequest);
        game_request = kGameRequestMessage;
        write_at<i8>(save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
    } else if (step == 1 && game_request != kGameRequestMessage) {
        clear_script_active();
        write_at<u8>(save_data, kSaveSceneEventModeOffset, kSceneEventNone);
        write_at<i8>(save_data, kSaveSceneEventStepOffset, 0);
        write_at<u8>(save_data, kSaveSceneEventSelectionOffset, 0u);
    }
}

struct MasterMenuContext {
    u8* save_data;
    u16* area_walk_flags;
    u8* emi_stream_flags;
    const u8* area_scene_mode;
    IntFn archive_load;
    LoadFamilyFn archive_load_family;
    ReadyFn is_ready;
    IntFn palette_copy;
    VoidFn init_master_menu;
    VoidFn update_master_menu;
    VoidFn clear_script_active;
};

inline void advance_master_step(u8* save_data, i8 step) noexcept {
    write_at<i8>(save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
}

inline void panel_open_master(const MasterMenuContext& ctx) {
    const i8 step = read_at<i8>(ctx.save_data, kSaveSceneEventStepOffset);
    switch (static_cast<MasterMenuStep>(step)) {
    case MasterMenuStep::Load:
        *ctx.area_walk_flags = static_cast<u16>(*ctx.area_walk_flags | kAreaWalkBusyAll);
        ctx.archive_load(kEmiSlotSisyou);
        advance_master_step(ctx.save_data, step);
        return;
    case MasterMenuStep::Init:
        if (ctx.is_ready() != 0) {
            ctx.palette_copy(2);
            ctx.init_master_menu();
            advance_master_step(ctx.save_data, step);
        }
        return;
    case MasterMenuStep::Run:
        ctx.update_master_menu();
        return;
    case MasterMenuStep::ReloadParty: {
        *ctx.emi_stream_flags = 0x20u;
        const u8 loaded = read_at<u8>(ctx.save_data, kSaveEmiLoadedCharOffset);
        ctx.archive_load_family(loaded & kEmiLoadedIndexMask, kEmiFamilyPlayer);
        advance_master_step(ctx.save_data, step);
        return;
    }
    case MasterMenuStep::WaitExit:
        if (ctx.is_ready() != 0) {
            *ctx.area_walk_flags = static_cast<u16>(*ctx.area_walk_flags & ~kAreaWalkBusyAll);
            ctx.clear_script_active();
            write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
            write_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset, 0u);
        }
        return;
    case MasterMenuStep::WaitScene:
        if (*ctx.area_scene_mode == 2u) {
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
        }
        return;
    }
}

} // namespace bof3::ui_panel_ops
