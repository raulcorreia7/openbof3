#pragma once

#include <bof3/domain/scenario/desert_oasis.hpp>
#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::desert_lift {

inline constexpr u32 kMsgLiftStart = 1u;
inline constexpr u32 kMsgLiftEnd = 2u;
inline constexpr u32 kMsgLiftPrompt = 20u;

struct LiftOps {
    u8 (*spawn_lift_camera)(void* user, i16 angle_x, i16 angle_z, u8 layer){};
    void (*set_scene_event_flag)(void* user, u32 bit){};
    u8 (*actor_slot)(void* user){};
    void (*set_actor_slot)(void* user, u8 slot){};
    void (*spawn_lift_actor)(void* user, u8 slot){};
    void (*set_lift_actor_mode)(void* user, u8 slot, u8 mode){};
    void (*halve_camera_speed)(void* user){};
    void (*bgm_request)(void* user, i32 id){};
    u8 (*emi_ready)(void* user){};
    void (*wrap_lift_scroll)(void* user){};
};

inline void step_caer_xhan_lift_ride(Host& h, const LiftOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 15u:
        if (h.window_busy(h.user) == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_lift_actor(h.user, slot);
            }
            ops.wrap_lift_scroll(h.user);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = 16u;
        }
        break;
    case 16u:
        if (h.window_busy(h.user) == 0u) {
            ops.wrap_lift_scroll(h.user);
            h.start_message(h.user, kMsgLiftStart);
            h.set_game_request(h.user, kRequestMessage);
            ops.set_lift_actor_mode(h.user, ops.actor_slot(h.user), 2u);
            h.cursor->sub_step = 17u;
        }
        break;
    case 17u:
        ops.wrap_lift_scroll(h.user);
        break;
    case 18u:
        if (h.game_request(h.user) != kRequestMessage && ops.spawn_lift_camera(h.user, -0x4BA, 0x360, 0x78u) != 0u) {
            h.cursor->timer = 80u;
            h.cursor->sub_step = 19u;
            ops.halve_camera_speed(h.user);
        }
        ops.wrap_lift_scroll(h.user);
        break;
    case 19u:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 20u;
        }
        ops.wrap_lift_scroll(h.user);
        break;
    default:
        break;
    }
}

inline void step_caer_xhan_lift_end(Host& h, const LiftOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 20u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            wait_message(h, kMsgLiftEnd, 21u);
        }
        break;
    case 21u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = 22u;
        }
        break;
    case 22u:
        h.vars->bytes[3] = 0x20u;
        h.area_change(h.user, static_cast<i32>(kAreaMyriaStationWorkers), tile_coord(40), tile_coord(99), 0x8A);
        h.set_entry_mode(h.user, kSlotNone);
        h.set_request_type(h.user, kSlotNone);
        h.set_prev_selection(h.user, kSlotNone);
        h.cursor->sub_step = 23u;
        break;
    case 23u:
        if (h.window_busy(h.user) == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            ops.bgm_request(h.user, 0x8C);
            h.cursor->sub_step = 24u;
        }
        break;
    case 24u:
        if (h.vars->bytes[3] == 0x31u && ops.emi_ready(h.user) != 0u) {
            h.vars->bytes[3] = static_cast<u8>(h.vars->bytes[3] + 1u);
            h.set_flag(h.user, 0x11u);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_caer_xhan_lift_setup(Host& h, const LiftOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[0] = 0u;
        h.set_flag(h.user, 0x10u);
        h.area_change(h.user, static_cast<i32>(kAreaCaerXhanLiftArea), tile_coord(24), tile_half_coord(38),
                      kAreaEntryLoad | kFacingUpRight);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u && ops.spawn_lift_camera(h.user, -0x344, 0x284, 0x98u) != 0u) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 2u && ops.spawn_lift_camera(h.user, -0x2AA, static_cast<i16>(kAngle45), 0x98u) != 0u) {
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_caer_xhan_lift(Host& h, const LiftOps& ops) noexcept {
    if (h.cursor->sub_step <= 2u) {
        step_caer_xhan_lift_setup(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 10u:
        h.setup_party(h.user, 3);
        h.cursor->sub_step = 11u;
        break;
    case 11u:
        if (h.vars->bytes[3] == 0x18u) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            wait_message(h, kMsgLiftPrompt, 13u);
        }
        break;
    case 13u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = 14u;
        }
        break;
    case 14u:
        ops.set_scene_event_flag(h.user, 0x46u);
        h.area_change(h.user, static_cast<i32>(kAreaCaerXhanLiftRide), tile_coord(28), tile_coord(12),
                      kAreaEntryLoad | kFacingUpLeft);
        h.set_entry_mode(h.user, kSlotNone);
        h.set_request_type(h.user, kSlotNone);
        h.set_prev_selection(h.user, 0x27u);
        h.cursor->sub_step = 15u;
        break;
    default:
        if (h.cursor->sub_step <= 19u) {
            step_caer_xhan_lift_ride(h, ops);
        } else {
            step_caer_xhan_lift_end(h, ops);
        }
        break;
    }
}

} // namespace bof3::domain::scenario::desert_lift
