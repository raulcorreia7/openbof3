#pragma once

#include <bof3/types.hpp>

#include <cstddef>
#include <cstring>

namespace bof3::game_ops {

// Script/scene active flags verified against LP64 objdump -dr.
inline constexpr u8 kScenarioStateScriptActive = 0x40u;
inline constexpr u16 kGameFlagScriptActive = 0x0100u;

// Scenario/area/scene table strides and byte offsets (LP64 verified).
inline constexpr usize kScenarioHandlerUpdateOffset = 0x00u;
inline constexpr usize kScenarioHandlerRecordOffset = 0x08u;
inline constexpr usize kScenarioHandlerCallOffset = 0x20u;
inline constexpr usize kAreaHookCount = 28u;
inline constexpr usize kAreaHookStride = 0x10u;
inline constexpr usize kAreaHookMapOffset = 0x00u;
inline constexpr usize kAreaHookHandlerOffset = 0x08u;

inline constexpr usize kActorCallbackIndexOffset = 0x8Au;
inline constexpr usize kActorMessageIdOffset = 0x8Cu;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorTypeOffset = 0x05u;
inline constexpr usize kActorLayerOffset = 0x09u;
inline constexpr usize kSpawnedActorStride = 0x88u;

inline constexpr u16 kActorMessageObjectBit = 0x4000u;
inline constexpr u8 kActorCallbackNone = 0xFFu;
inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorTypeToggleLock = 4u;
inline constexpr u32 kSceneFlagToggleLock = 28u;
inline constexpr u32 kSceneFlagReturnPoint = 119u;

inline constexpr usize kSaveUnk10Offset = 0x10u;
inline constexpr usize kSaveSceneStepOffset = 0x12u;
inline constexpr usize kSaveSceneEventModeOffset = 0x13u;
inline constexpr usize kSaveSceneEventStepOffset = 0x14u;
inline constexpr usize kSaveSceneEventSelectionOffset = 0x15u;
inline constexpr usize kSaveSceneEventTimerOffset = 0x18u;
inline constexpr usize kSaveSceneFlagRowsOffset = 0x5B0u;
inline constexpr usize kSaveSceneEventFlagsOffset = 0x650u;
inline constexpr usize kSaveEventFlagsSize = 16u;
inline constexpr usize kSaveBgmIdOffset = 0x751u;
inline constexpr usize kSaveReturnPointXOffset = 0x768u;
inline constexpr usize kSaveReturnPointYOffset = 0x76Cu;
inline constexpr usize kSaveReturnPointAreaIdOffset = 0x770u;
inline constexpr usize kSaveReturnPointPendingOffset = 0x772u;
inline constexpr usize kSaveFoundGenesOffset = 0xC70u;
inline constexpr usize kSceneFlagRowCount = 20u;
inline constexpr usize kSceneFlagRowBytes = 8u;
inline constexpr u8 kSceneStepUpdateEvent = 1u;
inline constexpr u8 kSceneEventNone = 0u;
inline constexpr u8 kSceneDefaultScriptVar = 0xF0u;

inline constexpr usize kGameAreaIdOffset = 0x00u;
inline constexpr usize kGameAreaRequestFlagsOffset = 0x02u;
inline constexpr usize kGameAreaCellTypeOffset = 0x03u;
inline constexpr usize kGameLeaderFacingOffset = 0x08u;
inline constexpr usize kGameLeaderCharIdOffset = 0x89u;
inline constexpr usize kGameFlagsOffset = 0x3FCu;
inline constexpr usize kSysThreadRequestOffset = 0x80u;

inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u8 kGameNone = 0xFFu;
inline constexpr u8 kFacingDownRight = 4u;
inline constexpr u8 kTriggerAnyFacing = 8u;
inline constexpr u8 kTriggerVerticalBit = 0x80u;
inline constexpr u8 kTriggerFacingMask = 0x0Fu;
inline constexpr usize kAreaTriggerStride = 5u;

inline constexpr u16 kAreaIdMomoTowerFirstFloor = 40u;
inline constexpr u16 kAreaIdMomoTowerTop = 48u;
inline constexpr u16 kAreaIdRelayPointAPlatform = 111u;
inline constexpr u16 kAreaIdCaerXhanLiftArea = 148u;
inline constexpr u16 kAreaIdMyriaStationWorkers = 167u;
inline constexpr u16 kAreaIdMyriaStationHeal = 169u;
inline constexpr u16 kAreaIdMyriaStationPlantRoom = 171u;
inline constexpr u16 kAreaIdMyriaStationAfterSamples = 173u;
inline constexpr u16 kAreaIdAdultCamp = 187u;

inline constexpr u8 kReturnPointRequestFlag = 0x40u;
inline constexpr u8 kReturnPointCellType = 1u;
inline constexpr u8 kReturnPointCellCode = 0xA1u;
inline constexpr i32 kReturnPointMinY = 0x107FFF;

inline constexpr u8 kGeneFoundShow = 0u;
inline constexpr u8 kGeneFoundWaitEnd = 1u;
inline constexpr i32 kGeneNameMessageBase = 0x4172;
inline constexpr i32 kMsgSystemFoundGene = 0xFA;
inline constexpr i32 kGeneFoundXaStream = 9;
inline constexpr i32 kGeneFoundXaChannel = 1;

inline constexpr i32 kScreenHalfWidth = 160;
inline constexpr i32 kMissingFileTextY = 100;
inline constexpr i32 kMissingFileIdY = 116;

using VoidFn = void (*)();
using RecordFn = void (*)(void* actor);
using CallFn = i8 (*)(i32 arg0, i32 arg1);
using AreaHookFn = i8 (*)(i32 x, i32 y, i32 offset, i32 area_id);
using SceneObjectFn = void (*)(void* actor, u8* event_flags);
using TableBaseFn = void* (*)(const char* name, const volatile void* default_base);
using ClearFlagFn = void (*)(u8* flags, u32 bit);
using SetFlagFn = void (*)(u8* flags, u32 bit);
using TestFlagFn = i32 (*)(const u8* flags, u32 bit);
using CellCodeFn = u8 (*)(i32 x, i32 y);
using AreaChangeFn = void (*)(u16 area_id, i32 x, i32 y, i32 facing);
using FindFreeActorFn = u8 (*)();
using ReturnHookArgFn = i8 (*)(i32 x, i32 y);
using ReturnHookNoArgFn = i8 (*)();
using DrawGlyphFn = void (*)(i32 x, i32 y, i32 mode, const u8* text);
using FormatIdFn = void (*)(char* out, const char* fmt, u8 b0, u8 b1, u8 b2);
using WaitTicksFn = void (*)(u32 ticks);
using GetMessageTextFn = const char* (*)(i32 id);
using RequestMessageFn = void (*)(i32 id);
using BgmIdFn = void (*)(i32 bgm_id);
using XaStartFn = void (*)(i32 stream, i32 channel);
using XaIdleFn = u8 (*)();

struct ReturnPointHooks {
    ReturnHookArgFn momo_first_floor = nullptr;
    ReturnHookArgFn momo_top = nullptr;
    ReturnHookArgFn relay_platform = nullptr;
    ReturnHookArgFn caer_xhan_lift = nullptr;
    ReturnHookArgFn myria_workers = nullptr;
    ReturnHookNoArgFn myria_heal = nullptr;
    ReturnHookNoArgFn myria_plant_room = nullptr;
    ReturnHookArgFn myria_after_samples = nullptr;
};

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

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

[[nodiscard]] inline i32 read_i32(const u8* ptr) noexcept {
    i32 value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

template <typename Fn> [[nodiscard]] inline Fn read_fn(const u8* ptr) noexcept {
    Fn fn = nullptr;
    std::memcpy(static_cast<void*>(&fn), ptr, sizeof(fn));
    return fn;
}

// Performs one iteration of the missing-file overlay loop.
inline void show_file_not_found_step(const u8* missing_text, const char* id_format, char* format_buffer,
                                     const u8* scratch_bytes, DrawGlyphFn draw_glyph, FormatIdFn format_id,
                                     WaitTicksFn thread_wait) {
    draw_glyph(kScreenHalfWidth, kMissingFileTextY, 0, missing_text);
    format_id(format_buffer, id_format, scratch_bytes[0], scratch_bytes[1], scratch_bytes[2]);
    draw_glyph(kScreenHalfWidth, kMissingFileIdY, 0, reinterpret_cast<const u8*>(format_buffer));
    thread_wait(1u);
}

// Clears SCENARIO_STATE_SCRIPT_ACTIVE and GAME_FLAG_SCRIPT_ACTIVE.
inline void clear_script_active(u8* scene_frame, u8* game) noexcept {
    scene_frame[1] = static_cast<u8>(scene_frame[1] & static_cast<u8>(~kScenarioStateScriptActive));
    const u16 flags = static_cast<u16>(read_u16(game + kGameFlagsOffset) & static_cast<u16>(~kGameFlagScriptActive));
    write_u16(game + kGameFlagsOffset, flags);
}

// Sets SCENARIO_STATE_SCRIPT_ACTIVE and GAME_FLAG_SCRIPT_ACTIVE, returning &scene_frame[1].
inline u8* set_script_active(u8* scene_frame, u8* game) noexcept {
    u8* flag_ptr = scene_frame + 1;
    *flag_ptr = static_cast<u8>(*flag_ptr | kScenarioStateScriptActive);
    const u16 flags = static_cast<u16>(read_u16(game + kGameFlagsOffset) | kGameFlagScriptActive);
    write_u16(game + kGameFlagsOffset, flags);
    return flag_ptr;
}

// Dispatches the active scenario's update callback (through Port_HookTableBase) and updates the scene.
inline void scenario_update(const void* default_handlers, const u8* scene_frame, TableBaseFn hook_table,
                            VoidFn update_scene) {
    const auto* const* handlers = static_cast<const u8* const*>(hook_table("scenario_handlers", default_handlers));
    const u8 raw_idx = scene_frame[0];
    const auto idx = (raw_idx >= 0x80u) ? (static_cast<isize>(raw_idx) - 256) : static_cast<isize>(raw_idx);
    const auto fn = read_fn<VoidFn>(handlers[idx] + kScenarioHandlerUpdateOffset);
    fn();
    update_scene();
}

// Dispatches an actor record to either Scene_DispatchObject (bit 0x4000) or the active scenario record handler.
inline void scenario_dispatch_record(u8* actor, const void* default_handlers, const u8* scene_frame,
                                     TableBaseFn hook_table, RecordFn dispatch_object) {
    const u16 message_id = read_u16(actor + kActorMessageIdOffset);
    if ((message_id & kActorMessageObjectBit) != 0u) {
        dispatch_object(actor);
    } else {
        const auto* const* handlers = static_cast<const u8* const*>(hook_table("scenario_handlers", default_handlers));
        const u8 raw_idx = scene_frame[0];
        const auto idx = (raw_idx >= 0x80u) ? (static_cast<isize>(raw_idx) - 256) : static_cast<isize>(raw_idx);
        const auto fn = read_fn<RecordFn>(handlers[idx] + kScenarioHandlerRecordOffset);
        fn(actor);
    }
    actor[kActorCallbackIndexOffset] = kActorCallbackNone;
}

// Scans the 28-entry area hook table for the current area ID and dispatches its handler.
[[nodiscard]] inline i8 call_area(i32 handler_x, i32 handler_y, const u8* game_area, const u8* area_hooks) {
    const u16 current = read_u16(game_area + kGameAreaIdOffset);
    for (usize count = 0; count < kAreaHookCount; ++count) {
        const usize offset = count * kAreaHookStride;
        const u8* row = area_hooks + offset;
        if (row[kAreaHookMapOffset] == current) {
            const auto fn = read_fn<AreaHookFn>(row + kAreaHookHandlerOffset);
            return fn(handler_x & 0xFFFF, handler_y & 0xFFFF, static_cast<i32>(offset), static_cast<i32>(current));
        }
    }
    return 0;
}

// Runs the active scenario's optional call handler, falling back to call_area when negative or null.
[[nodiscard]] inline i32 scenario_call(u16 arg0, u16 arg1, void** self_actor_slot, const void* default_handlers,
                                       const u8* scene_frame, TableBaseFn hook_table, i8 (*call_area_fn)(i32, i32)) {
    void* saved = *self_actor_slot;
    const auto* const* handlers = static_cast<const u8* const*>(hook_table("scenario_handlers", default_handlers));
    const u8 raw_idx = scene_frame[0];
    const auto idx = (raw_idx >= 0x80u) ? (static_cast<isize>(raw_idx) - 256) : static_cast<isize>(raw_idx);
    const auto handler = read_fn<CallFn>(handlers[idx] + kScenarioHandlerCallOffset);
    i32 result = -1;
    auto widen_i8 = [](i8 value) noexcept -> i32 {
        const auto raw = static_cast<u8>(value);
        return (raw >= 0x80u) ? (static_cast<i32>(raw) - 256) : static_cast<i32>(raw);
    };
    if (handler != nullptr) {
        result = widen_i8(handler(static_cast<i32>(arg0), static_cast<i32>(arg1)));
    }
    if (result < 0) {
        result = widen_i8(call_area_fn(static_cast<i32>(arg0), static_cast<i32>(arg1)));
    } else {
        result = 1;
    }
    *self_actor_slot = saved;
    return result;
}

// Matches a 5-byte area trigger table against current area ID, cell (x, y), and leader facing.
[[nodiscard]] inline i8 find_area_trigger(const u8* entry, u8 count, u16 x, u16 y, const u8* game_area,
                                          const u8* game) noexcept {
    if (count == 0u) {
        return -1;
    }
    const u16 area_id = read_u16(game_area + kGameAreaIdOffset);
    const u8 leader_facing = game[kGameLeaderFacingOffset];
    const u8 cell_x = static_cast<u8>(x);
    const u8 cell_y = static_cast<u8>(y);

    for (usize i = 0; i < count; ++i, entry += kAreaTriggerStride) {
        const u8 length = entry[4];
        if (length == 0u || entry[0] != area_id) {
            continue;
        }
        const bool vertical = (entry[3] & kTriggerVerticalBit) != 0u;
        bool matched = false;
        for (i32 j = static_cast<i32>(length) - 1; j >= 0; --j) {
            if (vertical) {
                if (cell_x == entry[1] && cell_y == static_cast<u8>(entry[2] + j)) {
                    matched = true;
                    break;
                }
            } else {
                if (cell_x == static_cast<u8>(entry[1] + j) && cell_y == entry[2]) {
                    matched = true;
                    break;
                }
            }
        }
        if (matched) {
            const u8 trigger_facing = static_cast<u8>(entry[3] & kTriggerFacingMask);
            if (trigger_facing == kTriggerAnyFacing || trigger_facing == leader_facing) {
                return static_cast<i8>(i);
            }
        }
    }
    return -1;
}

// Dispatches a signed-byte indexed handler table entry when non-null.
inline void dispatch_signed_byte(const VoidFn* table, i8 index) {
    const auto raw_idx = static_cast<u8>(index);
    const auto idx = (raw_idx >= 0x80u) ? (static_cast<isize>(raw_idx) - 256) : static_cast<isize>(raw_idx);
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
    write_u16(save_data + kSaveSceneEventTimerOffset, 0u);
    std::memcpy(save_data + kSaveSceneEventFlagsOffset, default_flags, kSaveEventFlagsSize);
}

// Dispatches the active scene event handler.
inline void update_event(const VoidFn* scene_events, const u8* save_data) {
    dispatch_signed_byte(scene_events, static_cast<i8>(save_data[kSaveSceneEventModeOffset]));
}

// Checks whether the player stepped onto a pending return-point tile and requests the area change.
[[nodiscard]] inline bool test_return_point(i32 candidate_x, i32 candidate_y, const u8* game_area, u8* save_data,
                                            CellCodeFn cell_code, TestFlagFn test_flag, ClearFlagFn clear_flag,
                                            AreaChangeFn request_area_change) {
    if (read_u16(game_area + kGameAreaIdOffset) == kAreaIdAdultCamp) {
        return false;
    }
    if (game_area[kGameAreaRequestFlagsOffset] != kReturnPointRequestFlag ||
        game_area[kGameAreaCellTypeOffset] != kReturnPointCellType) {
        return false;
    }
    const u8 code = cell_code(candidate_x >> 16, (candidate_y + 0x8000) >> 16);
    if (code != kReturnPointCellCode || candidate_y <= kReturnPointMinY) {
        return false;
    }
    u8* event_flags = save_data + kSaveSceneEventFlagsOffset;
    if (test_flag(event_flags, kSceneFlagReturnPoint) == 0) {
        return false;
    }
    save_data[kSaveReturnPointPendingOffset] = 0u;
    clear_flag(event_flags, kSceneFlagReturnPoint);
    request_area_change(read_u16(save_data + kSaveReturnPointAreaIdOffset),
                        read_i32(save_data + kSaveReturnPointXOffset), read_i32(save_data + kSaveReturnPointYOffset),
                        kFacingDownRight);
    return true;
}

// Dispatches the area-specific return-point hook matching the current area ID.
[[nodiscard]] inline i8 run_return_point_hook(i32 handler_x, i32 handler_y, const u8* game_area,
                                              const ReturnPointHooks& hooks) {
    switch (read_u16(game_area + kGameAreaIdOffset)) {
    case kAreaIdMomoTowerFirstFloor:
        return hooks.momo_first_floor(handler_x, handler_y);
    case kAreaIdMomoTowerTop:
        return hooks.momo_top(handler_x, handler_y);
    case kAreaIdRelayPointAPlatform:
        return hooks.relay_platform(handler_x, handler_y);
    case kAreaIdCaerXhanLiftArea:
        return hooks.caer_xhan_lift(handler_x, handler_y);
    case kAreaIdMyriaStationWorkers:
        return hooks.myria_workers(handler_x, handler_y);
    case kAreaIdMyriaStationHeal:
        return hooks.myria_heal();
    case kAreaIdMyriaStationPlantRoom:
        return hooks.myria_plant_room();
    case kAreaIdMyriaStationAfterSamples:
        return hooks.myria_after_samples(handler_x, handler_y);
    default:
        return 0;
    }
}

// Runs the two-step found-gene scene event (flag, message, XA stream, BGM pause/resume).
inline void run_gene_found(u8* save_data, u8* sys_threads, u8* script_actor, char* text_var0, const GeneFoundOps& ops) {
    const u8 step = save_data[kSaveSceneEventStepOffset];
    u8* request = sys_threads + kSysThreadRequestOffset;
    if (step == kGeneFoundShow) {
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
        return;
    }
    if (step == kGeneFoundWaitEnd) {
        if (ops.xa_is_idle() != 0u && *request != kGameRequestMessage) {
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
    }
}

// Bounds-checked lookup into g_SaveData.scene_flag_rows (20 rows x 8 bytes at 0x5B0).
[[nodiscard]] inline const u8* scene_flag_row(const u8* save_data, u8 scene, u8 bit) noexcept {
    if (scene >= kSceneFlagRowCount || bit >= kSceneFlagRowBytes * 8u) {
        return nullptr;
    }
    return save_data + kSaveSceneFlagRowsOffset + (static_cast<usize>(scene) * kSceneFlagRowBytes);
}

} // namespace bof3::game_ops
