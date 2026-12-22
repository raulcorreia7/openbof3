#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::area_action {

// Fixed LP64 offsets verified against decomp headers and objdump -dr on emi+etc+game+00.
inline constexpr u32 kScratchpadBaseAddr = 0x1F800000u;
inline constexpr usize kScratchpadSelfOffset = 0x48u;

inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorStepVarOffset = 0x04u;     // vars[1]
inline constexpr usize kActorOptionFlagsOffset = 0x07u; // option_flags
inline constexpr usize kActorDirectionOffset = 0x08u;   // direction
inline constexpr usize kActorParamSlotOffset = 0x0Bu;   // param.actor_slot
inline constexpr usize kActorTintROffset = 0x6Du;       // tint.rgb.r / tint.delta.r
inline constexpr usize kActorTintGOffset = 0x6Eu;       // tint.rgb.g
inline constexpr usize kActorTintBOffset = 0x6Fu;       // tint.rgb.b
inline constexpr usize kActorInteractionOffset = 0x84u; // interaction_flags
inline constexpr usize kActorActionIndexOffset = 0xA4u; // action_index

inline constexpr usize kGameLeaderFacingOffset = 0x08u; // g_Game.members[0].facing
inline constexpr usize kGameFlagsOffset = 0x3FCu;       // g_Game.flags (u16)
inline constexpr usize kGameAreaIdOffset = 0x00u;       // g_GameArea.area_id (u16)
inline constexpr usize kAreaLoadScriptsOffset = 0x78u;  // AreaLoad::area_scripts (LP64 ptr)
inline constexpr usize kAreaRuntimeDefsOffset = 0x08u;  // AreaRuntimePointers::scene_actor_defs (LP64 ptr)
inline constexpr usize kSceneActorDefStride = 0x08u;    // SceneActorDef stride
inline constexpr usize kSysThreadRequestOffset = 0x80u; // g_SysThreads[0].tail.game_entry.request
inline constexpr usize kSpawnedActorStride = 0x88u;     // SpawnedActor stride

inline constexpr u8 kActorOptRouteLocked = 0x08u;
inline constexpr u8 kActorInteractionPending = 0x01u;
inline constexpr u8 kActorInUseFlag = 0x01u;
inline constexpr u8 kActionIndexMask = 0x7Fu;
inline constexpr u8 kActionIndexRolledFlag = 0x80u;
inline constexpr i32 kActionIndexBuiltin = 127;
inline constexpr u16 kGameFlagScriptActive = 0x0100u;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr i32 kMsgSystemFoundZenny = 5;
inline constexpr u8 kFadeTintStart = 0xB0u; // -0x50
inline constexpr u8 kFadeTintStep = 0x10u;

inline constexpr u8 kStepRoll = 0u;
inline constexpr u8 kStepSmallFind = 1u;
inline constexpr u8 kStepLargeFind = 2u;
inline constexpr u8 kStepEnd = 3u;
inline constexpr u8 kStepMessage = 4u;
inline constexpr u8 kStepFade = 5u;

inline constexpr u8 kFadeStepNone = 0u;
inline constexpr u8 kFadeStepSmallFind = 1u;
inline constexpr u8 kFadeStepLargeFind = 2u;
inline constexpr u8 kFadeStepRoll = 3u;

inline constexpr i32 kHookZennyGain = 1;
inline constexpr i32 kHookZennyRollSource = 2;

inline constexpr usize kActionStepHandlerCount = 5u;
inline constexpr usize kActionFadeStepHandlerCount = 6u;
inline constexpr usize kReactHandlerCount = 2u;

using VoidFn = void (*)(void);
using AreaActionFn = void (*)(i32 step_index, i32 action_index);
using GetSelfFn = u8* (*)(void);
using HookTableBaseFn = void* (*)(const char* name, const volatile void* default_base);
using HookValueFn = i64 (*)(i32 id, i64 value, i32 source);
using RandFn = i32 (*)(void);
using DispatchSelectorFn = void (*)(i32 selector);
using SpawnSceneActorFn = void (*)(i32 slot);
using AddZennyFn = void (*)(i32 amount, i32 mode);
using SpawnTossFn = void (*)(i32 actor_index);
using FormatFindFn = void (*)(u8 message_id);
using MessageRequestFn = void (*)(i32 message_id);

struct ActionEnv {
    GetSelfFn get_self = nullptr;
    u8* current_actor = nullptr;
    const u8* actors_base = nullptr;
    const u8* spawned_actors = nullptr;
    u8* game = nullptr;
    u8* sys_threads = nullptr;
    const u8* find_zenny = nullptr;
    RandFn rand_fn = nullptr;
    HookValueFn hook_value = nullptr;
    DispatchSelectorFn script_dispatch = nullptr;
    SpawnSceneActorFn spawn_scene_actor = nullptr;
    AddZennyFn add_zenny = nullptr;
    SpawnTossFn spawn_toss = nullptr;
    FormatFindFn format_find = nullptr;
    MessageRequestFn message_request = nullptr;
};

struct RollConfig {
    i32 miss_actor_slot = 0;
    i32 small_zenny_amount = 0;
    i32 large_zenny_amount = 0;
    u8 small_step = 0u;
    u8 large_step = 0u;
    u8 end_step = 0u;
    bool apply_fade_tint = false;
};

inline constexpr RollConfig kRollStepConfig{
    .miss_actor_slot = 3,
    .small_zenny_amount = 2,
    .large_zenny_amount = 5,
    .small_step = kStepSmallFind,
    .large_step = kStepLargeFind,
    .end_step = kStepEnd,
    .apply_fade_tint = false,
};

inline constexpr RollConfig kRollAltStepConfig{
    .miss_actor_slot = 5,
    .small_zenny_amount = 2,
    .large_zenny_amount = 5,
    .small_step = kStepSmallFind,
    .large_step = kStepLargeFind,
    .end_step = kStepEnd,
    .apply_fade_tint = false,
};

inline constexpr RollConfig kRollFadeConfig{
    .miss_actor_slot = 3,
    .small_zenny_amount = 1,
    .large_zenny_amount = 10,
    .small_step = kFadeStepLargeFind,
    .large_step = kFadeStepRoll,
    .end_step = kFadeStepSmallFind,
    .apply_fade_tint = true,
};

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    return bof3::domain::state::read_at<u16>(ptr, 0u);
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    bof3::domain::state::write_at<u16>(ptr, 0u, value);
}

template <typename T> [[nodiscard]] inline T read_ptr(const u8* ptr) noexcept {
    T value = nullptr;
    std::memcpy(static_cast<void*>(&value), ptr, sizeof(value));
    return value;
}

} // namespace bof3::area_action
