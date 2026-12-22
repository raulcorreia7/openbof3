#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::state {

// Script/scene active flags verified against LP64 objdump -dr.
inline constexpr u8 kScenarioStateScriptActive = 0x40u;
inline constexpr u16 kGameFlagScriptActive = 0x0100u;

// Scenario/area/scene table strides and byte offsets (LP64 verified).
inline constexpr usize kScenarioHandlerUpdateOffset = 0x00u;
inline constexpr usize kScenarioHandlerRecordOffset = 0x08u;
inline constexpr usize kScenarioHandlerCallOffset = 0x20u;

inline constexpr usize kActorCallbackIndexOffset = 0x8Au;
inline constexpr usize kActorMessageIdOffset = 0x8Cu;
inline constexpr u16 kActorMessageObjectBit = 0x4000u;
inline constexpr u8 kActorCallbackNone = 0xFFu;

inline constexpr usize kSaveSceneStepOffset = 0x12u;
inline constexpr usize kSaveSceneEventFlagsOffset = 0x650u;
inline constexpr usize kSaveSceneFlagRowsOffset = 0x5B0u;
inline constexpr usize kSceneFlagRowCount = 20u;
inline constexpr usize kSceneFlagRowBytes = 8u;
inline constexpr u8 kSceneDefaultScriptVar = 0xF0u;

inline constexpr usize kGameAreaIdOffset = 0x00u;
inline constexpr usize kGameAreaCellTypeOffset = 0x03u;
inline constexpr usize kGameLeaderCharIdOffset = 0x89u;
inline constexpr usize kGameFlagsOffset = 0x3FCu;

using VoidFn = void (*)();
using RecordFn = void (*)(void* actor);
using CallFn = i8 (*)(i32 arg0, i32 arg1);
using SceneObjectFn = void (*)(void* actor, u8* event_flags);
using TableBaseFn = void* (*)(const char* name, const volatile void* default_base);

// Clears SCENARIO_STATE_SCRIPT_ACTIVE and GAME_FLAG_SCRIPT_ACTIVE.
inline void clear_script_active(u8* scene_frame, u8* game) noexcept {
    scene_frame[1] = static_cast<u8>(scene_frame[1] & static_cast<u8>(~kScenarioStateScriptActive));
    const u16 flags = static_cast<u16>(read_at<u16>(game, kGameFlagsOffset) & static_cast<u16>(~kGameFlagScriptActive));
    write_at<u16>(game, kGameFlagsOffset, flags);
}

// Sets SCENARIO_STATE_SCRIPT_ACTIVE and GAME_FLAG_SCRIPT_ACTIVE, returning &scene_frame[1].
inline u8* set_script_active(u8* scene_frame, u8* game) noexcept {
    u8* flag_ptr = scene_frame + 1;
    *flag_ptr = static_cast<u8>(*flag_ptr | kScenarioStateScriptActive);
    const u16 flags = static_cast<u16>(read_at<u16>(game, kGameFlagsOffset) | kGameFlagScriptActive);
    write_at<u16>(game, kGameFlagsOffset, flags);
    return flag_ptr;
}

// Dispatches the active scenario's update callback (through Port_HookTableBase) and updates the scene.
inline void scenario_update(const void* default_handlers, const u8* scene_frame, TableBaseFn hook_table,
                            VoidFn update_scene) {
    const auto* const* handlers = static_cast<const u8* const*>(hook_table("scenario_handlers", default_handlers));
    const isize idx = sign_extend_index(scene_frame[0]);
    const auto fn = read_fn<VoidFn>(handlers[idx] + kScenarioHandlerUpdateOffset);
    fn();
    update_scene();
}

// Dispatches an actor record to either Scene_DispatchObject (bit 0x4000) or the active scenario record handler.
inline void scenario_dispatch_record(u8* actor, const void* default_handlers, const u8* scene_frame,
                                     TableBaseFn hook_table, RecordFn dispatch_object) {
    const u16 message_id = read_at<u16>(actor, kActorMessageIdOffset);
    if ((message_id & kActorMessageObjectBit) != 0u) {
        dispatch_object(actor);
    } else {
        const auto* const* handlers = static_cast<const u8* const*>(hook_table("scenario_handlers", default_handlers));
        const isize idx = sign_extend_index(scene_frame[0]);
        const auto fn = read_fn<RecordFn>(handlers[idx] + kScenarioHandlerRecordOffset);
        fn(actor);
    }
    actor[kActorCallbackIndexOffset] = kActorCallbackNone;
}

// Runs the active scenario's optional call handler, falling back to call_area when negative or null.
[[nodiscard]] inline i32 scenario_call(u16 arg0, u16 arg1, void** self_actor_slot, const void* default_handlers,
                                       const u8* scene_frame, TableBaseFn hook_table, i8 (*call_area_fn)(i32, i32)) {
    void* saved = *self_actor_slot;
    const auto* const* handlers = static_cast<const u8* const*>(hook_table("scenario_handlers", default_handlers));
    const isize idx = sign_extend_index(scene_frame[0]);
    const auto handler = read_fn<CallFn>(handlers[idx] + kScenarioHandlerCallOffset);
    i32 result = -1;
    if (handler != nullptr) {
        result = sign_extend_u8(static_cast<u8>(handler(static_cast<i32>(arg0), static_cast<i32>(arg1))));
    }
    if (result < 0) {
        result = sign_extend_u8(static_cast<u8>(call_area_fn(static_cast<i32>(arg0), static_cast<i32>(arg1))));
    } else {
        result = 1;
    }
    *self_actor_slot = saved;
    return result;
}

// Dispatches a signed-byte indexed handler table entry when non-null.
inline void dispatch_signed_byte(const VoidFn* table, i8 index) {
    const isize idx = sign_extend_index(static_cast<u8>(index));
    const VoidFn fn = table[idx];
    if (fn != nullptr) {
        fn();
    }
}

// Dispatches the active scene step handler.
inline void update_scene(const VoidFn* scene_step_handlers, const u8* save_data) {
    dispatch_signed_byte(scene_step_handlers, static_cast<i8>(save_data[kSaveSceneStepOffset]));
}

// Dispatches a scene object callback with (actor, save_data.scene_event_flags).
inline void dispatch_scene_object(u8* actor, const SceneObjectFn* scene_objects, u8* save_data) {
    const auto idx = static_cast<usize>(actor[kActorCallbackIndexOffset]);
    scene_objects[idx](actor, save_data + kSaveSceneEventFlagsOffset);
}

// Sets script variable 0 to 0xF0 and returns 0.
[[nodiscard]] inline i32 default_scene_handler(u8* scene_frame) noexcept {
    scene_frame[0x10] = kSceneDefaultScriptVar;
    return 0;
}

// Bounds-checked lookup into g_SaveData.scene_flag_rows (20 rows x 8 bytes at 0x5B0).
[[nodiscard]] inline const u8* scene_flag_row(const u8* save_data, u8 scene, u8 bit) noexcept {
    if (scene >= kSceneFlagRowCount || bit >= kSceneFlagRowBytes * 8u) {
        return nullptr;
    }
    return save_data + kSaveSceneFlagRowsOffset + (static_cast<usize>(scene) * kSceneFlagRowBytes);
}

} // namespace bof3::domain::state
