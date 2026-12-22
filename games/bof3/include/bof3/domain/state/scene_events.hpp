#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain::state {

inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorTypeOffset = 0x05u;
inline constexpr usize kActorLayerOffset = 0x09u;
inline constexpr usize kSpawnedActorStride = 0x88u;

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorTypeToggleLock = 4u;
inline constexpr u32 kSceneFlagToggleLock = 28u;

inline constexpr usize kSaveUnk10Offset = 0x10u;
inline constexpr usize kSaveSceneEventModeOffset = 0x13u;
inline constexpr usize kSaveSceneEventStepOffset = 0x14u;
inline constexpr usize kSaveSceneEventSelectionOffset = 0x15u;
// Offset used by Scene_ResetEventState (0x18u) in retail game_ops.hpp.
inline constexpr usize kResetEventTimerOffset = 0x18u;
inline constexpr usize kSaveEventFlagsSize = 16u;
inline constexpr usize kSaveBgmIdOffset = 0x751u;
inline constexpr usize kSaveFoundGenesOffset = 0xC70u;

inline constexpr u8 kSceneStepUpdateEvent = 1u;
inline constexpr u8 kSceneEventNone = 0u;
inline constexpr usize kSysThreadRequestOffset = 0x80u;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u8 kGameNone = 0xFFu;

inline constexpr u8 kGeneFoundShow = 0u;
inline constexpr u8 kGeneFoundWaitEnd = 1u;
inline constexpr i32 kGeneNameMessageBase = 0x4172;
inline constexpr i32 kMsgSystemFoundGene = 0xFA;
inline constexpr i32 kGeneFoundXaStream = 9;
inline constexpr i32 kGeneFoundXaChannel = 1;

using ClearFlagFn = void (*)(u8* flags, u32 bit);
using SetFlagFn = void (*)(u8* flags, u32 bit);
using FindFreeActorFn = u8 (*)();
using GetMessageTextFn = const char* (*)(i32 id);
using RequestMessageFn = void (*)(i32 id);
using BgmIdFn = void (*)(i32 bgm_id);
using XaStartFn = void (*)(i32 stream, i32 channel);
using XaIdleFn = u8 (*)();

struct GeneFoundOps {
    SetFlagFn set_flag = nullptr;
    GetMessageTextFn get_message_text = nullptr;
    RequestMessageFn request_message = nullptr;
    BgmIdFn bgm_pause = nullptr;
    BgmIdFn bgm_resume = nullptr;
    XaStartFn xa_start = nullptr;
    XaIdleFn xa_is_idle = nullptr;
    VoidFn clear_script_active = nullptr;
};

// Decrements the active toggle-lock actor's timer, or clears scene flag 28 and the actor when zero.
inline void step_toggle_lock(u8* self_actor, u8* save_data, ClearFlagFn clear_flag, VoidFn actor_clear) {
    const u8 timer = self_actor[kActorTimerOffset];
    if (timer == 0u) {
        clear_flag(save_data + kSaveSceneEventFlagsOffset, kSceneFlagToggleLock);
        actor_clear();
        return;
    }
    self_actor[kActorTimerOffset] = static_cast<u8>(timer - 1u);
}

// Allocates a spawned actor slot for the toggle lock timer and sets scene flag 28.
inline void start_toggle_lock(i32 frames, u8* spawned_actors, u8* save_data, FindFreeActorFn find_free,
                              SetFlagFn set_flag) {
    const u8 index = find_free();
    if (index == kGameNone) {
        return;
    }
    u8* slot = spawned_actors + (static_cast<usize>(index) * kSpawnedActorStride);
    slot[kActorFlagsOffset] = kActorFlagInUse;
    slot[kActorTypeOffset] = kActorTypeToggleLock;
    slot[kActorLayerOffset] = static_cast<u8>(frames);
    set_flag(save_data + kSaveSceneEventFlagsOffset, kSceneFlagToggleLock);
}

// Resets scene event state fields and copies the 16-byte default event flag table.
inline void reset_event_state(u8* save_data, const u8* default_flags) noexcept {
    save_data[kSaveUnk10Offset] = 0u;
    save_data[kSaveUnk10Offset + 1u] = 0u;
    save_data[kSaveSceneStepOffset] = kSceneStepUpdateEvent;
    save_data[kSaveSceneEventModeOffset] = kSceneEventNone;
    save_data[kSaveSceneEventStepOffset] = 0u;
    save_data[kSaveSceneEventSelectionOffset] = 0u;
    save_data[kSaveSceneEventSelectionOffset + 1u] = 0u;
    save_data[kSaveSceneEventSelectionOffset + 2u] = 0u;
    write_at<u16>(save_data, kResetEventTimerOffset, 0u);
    std::memcpy(save_data + kSaveSceneEventFlagsOffset, default_flags, kSaveEventFlagsSize);
}

// Dispatches the active scene event handler.
inline void update_event(const VoidFn* scene_events, const u8* save_data) {
    dispatch_signed_byte(scene_events, static_cast<i8>(save_data[kSaveSceneEventModeOffset]));
}

inline void gene_found_show(u8* save_data, u8* request, char* text_var0, const GeneFoundOps& ops) {
    if (*request == kGameRequestMessage) {
        return;
    }
    const u8 selection = save_data[kSaveSceneEventSelectionOffset];
    ops.set_flag(save_data + kSaveFoundGenesOffset, selection);
    std::strncpy(text_var0, ops.get_message_text(static_cast<i32>(selection) + kGeneNameMessageBase), 8u);
    text_var0[8] = '\0';
    ops.request_message(kMsgSystemFoundGene);
    *request = kGameRequestMessage;
    const u8 bgm = save_data[kSaveBgmIdOffset];
    if (bgm != kGameNone) {
        ops.bgm_pause(bgm);
    }
    ops.xa_start(kGeneFoundXaStream, kGeneFoundXaChannel);
    save_data[kSaveSceneEventStepOffset] = kGeneFoundWaitEnd;
}

inline void gene_found_finish(u8* save_data, const u8* request, u8* script_actor, const GeneFoundOps& ops) {
    if (ops.xa_is_idle() == 0u || *request == kGameRequestMessage) {
        return;
    }
    const u8 bgm = save_data[kSaveBgmIdOffset];
    if (bgm != kGameNone) {
        ops.bgm_resume(bgm);
    }
    script_actor[0] = 0u;
    ops.clear_script_active();
    save_data[kSaveSceneEventModeOffset] = kSceneEventNone;
    save_data[kSaveSceneEventStepOffset] = kGeneFoundShow;
    save_data[kSaveSceneEventSelectionOffset] = 0u;
}

// Runs the two-step found-gene scene event (flag, message, XA stream, BGM pause/resume).
inline void run_gene_found(u8* save_data, u8* sys_threads, u8* script_actor, char* text_var0, const GeneFoundOps& ops) {
    const u8 step = save_data[kSaveSceneEventStepOffset];
    u8* request = sys_threads + kSysThreadRequestOffset;
    if (step == kGeneFoundShow) {
        gene_found_show(save_data, request, text_var0, ops);
        return;
    }
    if (step == kGeneFoundWaitEnd) {
        gene_found_finish(save_data, request, script_actor, ops);
    }
}

} // namespace bof3::domain::state
