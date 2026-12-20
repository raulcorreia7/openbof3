#include <bof3/field_controls.hpp>

#include "session_actor_motion.h"
#include "session_field.h"

struct ActorMotionPoint session_actor_motion_apply(struct ActorMotionPoint position, int velocity_x, int velocity_y) {
    const auto result =
        session_field_controls().motion.apply_velocity({position.x, position.y}, velocity_x, velocity_y);
    return {static_cast<int>(result.x), static_cast<int>(result.y)};
}

struct ActorMotionReset session_actor_motion_reset(struct ActorMotionReset state) {
    using Rules = bof3::ActorMotion;
    Rules::ResetState input{};
    input.self = {
        static_cast<std::uint8_t>(state.self.var0),
        static_cast<std::uint8_t>(state.self.var1),
        static_cast<std::uint8_t>(state.self.active_flags),
        static_cast<std::uint8_t>(state.self.counter),
        static_cast<std::uint8_t>(state.self.timer),
        state.self.scale_x,
        state.self.scale_y,
        state.self.angle_x,
        state.self.angle_y,
        state.self.angle_z,
    };
    input.current = {
        static_cast<std::uint8_t>(state.current.interaction_flags),
        static_cast<std::uint8_t>(state.current.timer_75),
        static_cast<std::uint8_t>(state.current.script_count),
        static_cast<std::uint8_t>(state.current.target_direction),
        static_cast<std::uint8_t>(state.current.callback_index),
        static_cast<std::uint8_t>(state.current.move_timer),
        static_cast<std::uint16_t>(state.current.script_cursor),
        static_cast<std::uint16_t>(state.current.roll_90),
    };
    const auto result = session_field_controls().motion.reset(input);

    struct ActorMotionReset output;
    output.self.var0 = result.self.var0;
    output.self.var1 = result.self.var1;
    output.self.active_flags = result.self.active_flags;
    output.self.counter = result.self.counter;
    output.self.timer = result.self.timer;
    output.self.scale_x = result.self.scale_x;
    output.self.scale_y = result.self.scale_y;
    output.self.angle_x = result.self.angle_x;
    output.self.angle_y = result.self.angle_y;
    output.self.angle_z = result.self.angle_z;
    output.current.interaction_flags = result.current.interaction_flags;
    output.current.timer_75 = result.current.timer_75;
    output.current.script_count = result.current.script_count;
    output.current.target_direction = result.current.target_direction;
    output.current.callback_index = result.current.callback_index;
    output.current.move_timer = result.current.move_timer;
    output.current.script_cursor = result.current.script_cursor;
    output.current.roll_90 = result.current.roll_90;
    return output;
}
