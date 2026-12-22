#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace bof3::area_action {

// Fixed LP64 offsets verified against decomp headers and objdump -dr on emi+etc+game+00.
inline constexpr u32 kScratchpadBaseAddr = 0x1F800000u;
inline constexpr std::size_t kScratchpadSelfOffset = 0x48u;

inline constexpr std::size_t kActorStride = 0x88u;
inline constexpr std::size_t kActorStepVarOffset = 0x04u;       // vars[1]
inline constexpr std::size_t kActorOptionFlagsOffset = 0x07u;   // option_flags
inline constexpr std::size_t kActorDirectionOffset = 0x08u;     // direction
inline constexpr std::size_t kActorParamSlotOffset = 0x0Bu;     // param.actor_slot
inline constexpr std::size_t kActorTintROffset = 0x6Du;         // tint.rgb.r / tint.delta.r
inline constexpr std::size_t kActorTintGOffset = 0x6Eu;         // tint.rgb.g
inline constexpr std::size_t kActorTintBOffset = 0x6Fu;         // tint.rgb.b
inline constexpr std::size_t kActorInteractionOffset = 0x84u;   // interaction_flags
inline constexpr std::size_t kActorActionIndexOffset = 0xA4u;   // action_index

inline constexpr std::size_t kGameLeaderFacingOffset = 0x08u;   // g_Game.members[0].facing
inline constexpr std::size_t kGameFlagsOffset = 0x3FCu;         // g_Game.flags (u16)
inline constexpr std::size_t kGameAreaIdOffset = 0x00u;         // g_GameArea.area_id (u16)
inline constexpr std::size_t kAreaLoadScriptsOffset = 0x78u;    // AreaLoad::area_scripts (LP64 ptr)
inline constexpr std::size_t kAreaRuntimeDefsOffset = 0x08u;    // AreaRuntimePointers::scene_actor_defs (LP64 ptr)
inline constexpr std::size_t kSceneActorDefStride = 0x08u;      // SceneActorDef stride
inline constexpr std::size_t kSysThreadRequestOffset = 0x80u;   // g_SysThreads[0].tail.game_entry.request
inline constexpr std::size_t kSpawnedActorStride = 0x88u;       // SpawnedActor stride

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

inline constexpr std::size_t kActionStepHandlerCount = 5u;
inline constexpr std::size_t kActionFadeStepHandlerCount = 6u;
inline constexpr std::size_t kReactHandlerCount = 2u;

using VoidFn = void (*)(void);
using AreaActionFn = void (*)(i32 step_index, i32 action_index);
using GetSelfFn = u8* (*)(void);
using HookTableBaseFn = void* (*)(const char* name, const volatile void* default_base);
using HookValueFn = std::int64_t (*)(i32 id, std::int64_t value, i32 source);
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
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

template <typename T>
[[nodiscard]] inline T read_ptr(const u8* ptr) noexcept {
    T value = nullptr;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

template <std::size_t N>
inline void dispatch_step(const std::array<VoidFn, N>& handlers, const u8* self) {
    const VoidFn fn = handlers[self[kActorStepVarOffset]];
    fn();
}

inline void run_action(i32 step_index, const u8* current_actor, const u8* game_area,
                       const void* const* area_loads, const AreaActionFn* area_actions,
                       HookTableBaseFn hook_table_base) {
    const i32 index = static_cast<i32>(current_actor[kActorActionIndexOffset] & kActionIndexMask);
    AreaActionFn handler = nullptr;
    if (index != kActionIndexBuiltin) {
        const auto* loads = static_cast<const u8* const*>(hook_table_base("area_loads", area_loads));
        const u16 area_id = read_u16(game_area + kGameAreaIdOffset);
        const u8* area = loads[area_id];
        if (area == nullptr) {
            return;
        }
        const auto* scripts = read_ptr<const AreaActionFn*>(area + kAreaLoadScriptsOffset);
        if (scripts == nullptr) {
            return;
        }
        handler = scripts[index];
    } else {
        handler = area_actions[static_cast<i16>(step_index)];
    }
    if (handler != nullptr) {
        handler(step_index, index);
    }
}

[[nodiscard]] inline i32 get_scene_actor_def_id(i32 index, const u8* area_runtime) noexcept {
    const u8* defs = read_ptr<const u8*>(area_runtime + kAreaRuntimeDefsOffset);
    return static_cast<i32>(read_u16(defs + static_cast<std::size_t>(static_cast<u16>(index)) * kSceneActorDefStride));
}

inline void clear_pending(u8* current_actor) noexcept {
    current_actor[kActorInteractionOffset] =
        static_cast<u8>(current_actor[kActorInteractionOffset] & ~kActorInteractionPending);
}

inline void finish_action(const ActionEnv& env, u8* self) {
    if ((self[kActorOptionFlagsOffset] & kActorOptRouteLocked) == 0u) {
        env.script_dispatch(static_cast<i32>(self[kActorDirectionOffset]));
    }
    clear_pending(env.current_actor);
    const u16 flags = static_cast<u16>(read_u16(env.game + kGameFlagsOffset) & ~kGameFlagScriptActive);
    write_u16(env.game + kGameFlagsOffset, flags);
    env.get_self()[kActorStepVarOffset] = kStepRoll;
}

inline void show_zenny_message(const ActionEnv& env, u8 message_id) {
    env.format_find(message_id);
    env.message_request(kMsgSystemFoundZenny);
    env.sys_threads[kSysThreadRequestOffset] = kGameRequestMessage;
    env.get_self()[kActorStepVarOffset] = kStepMessage;
}

[[nodiscard]] inline bool spawned_actor_in_use(const u8* spawned_actors, const u8* self) noexcept {
    const std::size_t slot = self[kActorParamSlotOffset];
    return (spawned_actors[slot * kSpawnedActorStride] & kActorInUseFlag) != 0u;
}

inline void show_find(const ActionEnv& env) {
    u8* self = env.get_self();
    if (spawned_actor_in_use(env.spawned_actors, self)) {
        return;
    }
    const u8 message_id = env.find_zenny[self[kActorStepVarOffset]];
    if (message_id != 0u) {
        show_zenny_message(env, message_id);
        return;
    }
    self[kActorStepVarOffset] = kStepFade;
}

inline void wait_message_fade(const ActionEnv& env) noexcept {
    if (env.sys_threads[kSysThreadRequestOffset] == kGameRequestMessage) {
        return;
    }
    env.get_self()[kActorStepVarOffset] = kStepFade;
}

inline void step_fade(const ActionEnv& env) {
    u8* self = env.get_self();
    if (self[kActorTintROffset] == 0u) {
        finish_action(env, self);
        return;
    }
    self[kActorTintROffset] = static_cast<u8>(self[kActorTintROffset] + kFadeTintStep);
    u8* self_b = env.get_self();
    self_b[kActorTintBOffset] = static_cast<u8>(self_b[kActorTintBOffset] + kFadeTintStep);
    u8* self_g = env.get_self();
    self_g[kActorTintGOffset] = static_cast<u8>(self_g[kActorTintGOffset] + kFadeTintStep);
}

inline void show_fixed_zenny(const ActionEnv& env, u8 amount) {
    if (!spawned_actor_in_use(env.spawned_actors, env.get_self())) {
        show_zenny_message(env, amount);
    }
}

inline void end_action(const ActionEnv& env) {
    u8* self = env.get_self();
    if (spawned_actor_in_use(env.spawned_actors, self)) {
        return;
    }
    finish_action(env, self);
}

inline void wait_message_end(const ActionEnv& env) {
    if (env.sys_threads[kSysThreadRequestOffset] == kGameRequestMessage) {
        return;
    }
    finish_action(env, env.get_self());
}

inline void react_action(const ActionEnv& env) {
    const u32 choice = static_cast<u32>(env.rand_fn()) & 0xFu;
    const u8* self = env.get_self();
    if ((self[kActorOptionFlagsOffset] & kActorOptRouteLocked) == 0u) {
        const i32 facing = static_cast<i32>((env.game[kGameLeaderFacingOffset] ^ 4u) & 7u);
        env.script_dispatch(facing);
    }
    env.spawn_scene_actor(choice >= 7u ? 2 : 3);
    const u16 flags = static_cast<u16>(read_u16(env.game + kGameFlagsOffset) | kGameFlagScriptActive);
    write_u16(env.game + kGameFlagsOffset, flags);
    env.get_self()[kActorStepVarOffset] = 1u;
}

inline void award_roll_zenny(const ActionEnv& env, i32 amount) {
    env.spawn_scene_actor(1);
    const auto hooked = static_cast<i32>(env.hook_value(kHookZennyGain, amount, kHookZennyRollSource));
    env.add_zenny(hooked, 0);
    const std::ptrdiff_t offset = env.current_actor - env.actors_base;
    const auto actor_index = static_cast<u8>(offset / static_cast<std::ptrdiff_t>(kActorStride));
    env.spawn_toss(static_cast<i32>(actor_index));
}

inline void roll_action(const ActionEnv& env, const RollConfig& cfg) {
    const u32 choice = static_cast<u32>(env.rand_fn()) & 0xFu;
    if ((env.get_self()[kActorOptionFlagsOffset] & kActorOptRouteLocked) == 0u) {
        const i32 facing = static_cast<i32>((env.game[kGameLeaderFacingOffset] ^ 4u) & 7u);
        env.script_dispatch(facing);
    }
    const u16 flags = static_cast<u16>(read_u16(env.game + kGameFlagsOffset) | kGameFlagScriptActive);
    write_u16(env.game + kGameFlagsOffset, flags);

    if ((env.current_actor[kActorActionIndexOffset] & kActionIndexRolledFlag) == 0u) {
        env.current_actor[kActorActionIndexOffset] =
            static_cast<u8>(env.current_actor[kActorActionIndexOffset] | kActionIndexRolledFlag);
        if (choice <= 3u) {
            env.spawn_scene_actor(1);
            env.get_self()[kActorStepVarOffset] = cfg.end_step;
        } else if (choice <= 6u) {
            award_roll_zenny(env, cfg.small_zenny_amount);
            env.get_self()[kActorStepVarOffset] = cfg.small_step;
        } else if (choice == 7u) {
            award_roll_zenny(env, cfg.large_zenny_amount);
            env.get_self()[kActorStepVarOffset] = cfg.large_step;
        } else {
            env.spawn_scene_actor(cfg.miss_actor_slot);
            env.get_self()[kActorStepVarOffset] = cfg.end_step;
        }
    } else {
        env.spawn_scene_actor(choice >= 8u ? 1 : cfg.miss_actor_slot);
        env.get_self()[kActorStepVarOffset] = cfg.end_step;
    }

    if (cfg.apply_fade_tint) {
        u8* self = env.get_self();
        self[kActorTintBOffset] = kFadeTintStart;
        self[kActorTintGOffset] = kFadeTintStart;
        self[kActorTintROffset] = kFadeTintStart;
    }
}

} // namespace bof3::area_action
