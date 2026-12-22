#pragma once

#include <bof3/domain/area/action_layout.hpp>
#include <bof3/types.hpp>

#include <array>

namespace bof3::area_action {

template <usize N> inline void dispatch_step(const std::array<VoidFn, N>& handlers, const u8* self) {
    const VoidFn fn = handlers[self[kActorStepVarOffset]];
    fn();
}

inline void run_action(i32 step_index, const u8* current_actor, const u8* game_area, const void* const* area_loads,
                       const AreaActionFn* area_actions, HookTableBaseFn hook_table_base) {
    const i32 index = static_cast<i32>(current_actor[kActorActionIndexOffset] & kActionIndexMask);
    AreaActionFn handler = nullptr;
    if (index != kActionIndexBuiltin) {
        const auto* loads =
            static_cast<const u8* const*>(hook_table_base("area_loads", static_cast<const volatile void*>(area_loads)));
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
    return static_cast<i32>(read_u16(defs + static_cast<usize>(static_cast<u16>(index)) * kSceneActorDefStride));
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

[[nodiscard]] inline bool spawned_actor_in_use(const u8* spawned_actors, const u8* self) noexcept {
    const usize slot = self[kActorParamSlotOffset];
    return (spawned_actors[slot * kSpawnedActorStride] & kActorInUseFlag) != 0u;
}

} // namespace bof3::area_action
