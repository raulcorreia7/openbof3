#pragma once

#include <bof3/domain/area/action_dispatch.hpp>
#include <bof3/domain/area/action_layout.hpp>
#include <bof3/types.hpp>

namespace bof3::area_action {

inline void show_zenny_message(const ActionEnv& env, u8 message_id) {
    env.format_find(message_id);
    env.message_request(kMsgSystemFoundZenny);
    env.sys_threads[kSysThreadRequestOffset] = kGameRequestMessage;
    env.get_self()[kActorStepVarOffset] = kStepMessage;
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
    const isize offset = env.current_actor - env.actors_base;
    const auto actor_index = static_cast<u8>(offset / static_cast<isize>(kActorStride));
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
