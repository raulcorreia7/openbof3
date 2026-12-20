#include "session_actor_motion.h"

#ifdef ACTOR_MOTION_BRIDGE_APPLY

MATCH void Actor_ApplyVelocity(void) {
    Actor* actor;
    struct ActorMotionPoint position;
    struct ActorMotionPoint moved;

    actor = SELF(Actor);
    position.x = actor->pos.x.fixed;
    position.y = actor->pos.y.fixed;
    moved = session_actor_motion_apply(position, actor->vel.x, actor->vel.y);
    actor->pos.x.fixed = moved.x;
    actor->pos.y.fixed = moved.y;
}

#endif /* ACTOR_MOTION_BRIDGE_APPLY */

#ifdef ACTOR_MOTION_BRIDGE_RESET

MATCH void Actor_ResetMotion(void) {
    Actor* actor;
    Actor* animation;
    struct ActorMotionReset state;

    actor = SELF(Actor);
    animation = g_CurrentActor;
    state.self.var0 = actor->vars[0];
    state.self.var1 = actor->vars[1];
    state.self.active_flags = actor->active_flags;
    state.self.counter = actor->counter;
    state.self.timer = actor->timer;
    state.self.scale_x = actor->scale.x;
    state.self.scale_y = actor->scale.y;
    state.self.angle_x = actor->angle.x;
    state.self.angle_y = actor->angle.y;
    state.self.angle_z = actor->angle.z;
    state.current.interaction_flags = animation->interaction_flags;
    state.current.timer_75 = animation->timer_75;
    state.current.script_count = animation->script_count;
    state.current.target_direction = animation->target_direction;
    state.current.callback_index = animation->callback_index;
    state.current.move_timer = animation->move_timer;
    state.current.script_cursor = animation->script_cursor;
    state.current.roll_90 = animation->roll_90;
    state = session_actor_motion_reset(state);
    actor->vars[0] = (u8)state.self.var0;
    actor->vars[1] = (u8)state.self.var1;
    actor->active_flags = (u8)state.self.active_flags;
    actor->counter = (u8)state.self.counter;
    actor->timer = (u8)state.self.timer;
    actor->scale.x = state.self.scale_x;
    actor->scale.y = state.self.scale_y;
    actor->angle.x = state.self.angle_x;
    actor->angle.y = state.self.angle_y;
    actor->angle.z = state.self.angle_z;
    animation->interaction_flags = (u8)state.current.interaction_flags;
    animation->timer_75 = (u8)state.current.timer_75;
    animation->script_count = (u8)state.current.script_count;
    animation->target_direction = (u8)state.current.target_direction;
    animation->callback_index = (u8)state.current.callback_index;
    animation->move_timer = (u8)state.current.move_timer;
    animation->script_cursor = (u16)state.current.script_cursor;
    animation->roll_90 = (u16)state.current.roll_90;
}

#endif /* ACTOR_MOTION_BRIDGE_RESET */
