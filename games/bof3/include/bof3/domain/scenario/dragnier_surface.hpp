#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::dragnier_surface {

inline constexpr u32 kMsgDragnierA = 20u;
inline constexpr u32 kMsgDragnierB = 38u;
inline constexpr u32 kMsgDragnierC = 42u;

struct DragnierOps {
    u8 (*actor_slot)(void* user){};
    void (*set_actor_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_cam_current)(void* user, u8 slot, i32 angle_z, u8 layer){};
    void (*spawn_cut_actor)(void* user, u8 slot){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 type){};
    void (*set_cam_tilt)(void* user, i16 angle_x, i16 offset_z){};
    void (*snap_member2_from_script_actor)(void* user){};
};

inline void step_dragnier_early_cut(Host& h, const DragnierOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 4u:
        if (h.vars->bytes[0] == 0x0Du) {
            h.set_flag(h.user, 0x11u);
            h.set_flag(h.user, 0x21u);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), 0x350000, 0x330000,
                          kAreaEntryLoad | kFacingDownRight);
            h.set_request_type(h.user, kSlotNone);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->sub_step = 5u;
        }
        break;
    case 5u:
        if (h.window_busy(h.user) == 0u) {
            h.clear_flag(h.user, 0x20u);
            h.cursor->timer = 60u;
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            ops.set_cam_tilt(h.user, -0x1CE, -0x780);
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cut_actor(h.user, slot);
            }
            h.cursor->sub_step = 7u;
        }
        break;
    default:
        break;
    }
}

inline void step_dragnier_early(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step >= 4u) {
        step_dragnier_early_cut(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), 0x3A8000, 0x1F8000,
                      kAreaEntryLoad | kFacingUpRight);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.vars->bytes[0] == 7u) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_cam_current(h.user, slot, kAngle45, 0x20u);
                h.cursor->sub_step = 2u;
            }
        }
        break;
    case 2u:
        if ((ops.spawned_flags(h.user, ops.actor_slot(h.user)) & kActorInUse) == 0u) {
            h.cursor->sub_step = 3u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x0Eu) {
            h.set_flag(h.user, 0x20u);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), 0x98000, 0x518000, 0x28);
            h.cursor->sub_step = 4u;
        }
        break;
    default:
        break;
    }
}

inline void step_dragnier_mid_fade(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 12u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, 0x22u);
            h.clear_flag(h.user, 0x21u);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), 0x90000, 0x4C0000,
                          kAreaEntryLoad | kFacingDown);
            h.set_entry_mode(h.user, kSlotNone);
            h.set_request_type(h.user, kSlotNone);
            h.cursor->sub_step = 13u;
        }
        break;
    case 13u:
        if (h.window_busy(h.user) == 0u) {
            h.set_ui_mode(h.user, kUiFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.cursor->sub_step = 14u;
        }
        break;
    case 14u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = 15u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 15u:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            h.set_flag(h.user, 0x12u);
            return_to_start(h);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x10u));
        }
        break;
    default:
        break;
    }
}

inline void step_dragnier_mid(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step >= 12u) {
        step_dragnier_mid_fade(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 7u:
        if ((ops.spawned_flags(h.user, ops.actor_slot(h.user)) & kActorInUse) == 0u) {
            h.cursor->sub_step = 8u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        }
        break;
    case 8u:
        if (h.vars->bytes[0] == 0x0Bu) {
            const u8 slot = h.find_free_spawned(h.user);
            ops.set_actor_slot(h.user, slot);
            if (slot != kSlotNone) {
                ops.spawn_typed_actor(h.user, slot, 0x81u);
            }
            h.cursor->sub_step = 9u;
        }
        break;
    case 9u:
        if (h.vars->bytes[0] == 0x0Cu) {
            h.set_ui_mode(h.user, kUiFadeOut);
            h.cursor->sub_step = 10u;
        }
        break;
    case 10u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->timer = 60u;
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 11u;
        }
        break;
    case 11u:
        h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        if (h.cursor->timer == 0u) {
            h.play_se(h.user, area_se(5u));
            wait_message(h, kMsgDragnierA, 12u);
        }
        break;
    default:
        break;
    }
}

inline void step_dragnier_late_end(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 27u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            wait_message(h, kMsgDragnierC, 28u);
        }
        break;
    case 28u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, 0x15u);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), 0xC8000, 0x218000, 0x89);
            h.cursor->sub_step = 29u;
        }
        break;
    case 29u:
        if (h.vars->bytes[0] == 0x0Au) {
            h.cursor->sub_step = 30u;
        }
        break;
    case 30u:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~0x10u)));
            h.set_flag(h.user, 0x16u);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_dragnier_late(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step >= 27u) {
        step_dragnier_late_end(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 20u:
        wait_message(h, kMsgDragnierB, 21u);
        break;
    case 21u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    case 25u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.run_scenario(h.user, 7);
            h.setup_party(h.user, 7);
            ops.snap_member2_from_script_actor(h.user);
            h.cursor->sub_step = 26u;
        }
        break;
    case 26u:
        if (h.vars->bytes[0] == 2u) {
            h.set_flag(h.user, 0x14u);
            h.clear_flag(h.user, 0x22u);
            h.area_change(h.user, static_cast<i32>(kAreaDragnierSurface), 0x78000, 0x508000, 0x88);
            h.set_entry_mode(h.user, kSlotNone);
            h.set_request_type(h.user, kSlotNone);
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 27u;
        }
        break;
    default:
        break;
    }
}

inline void step_dragnier_surface(Host& h, const DragnierOps& ops) noexcept {
    if (h.cursor->sub_step <= 6u) {
        step_dragnier_early(h, ops);
    } else if (h.cursor->sub_step <= 15u) {
        step_dragnier_mid(h, ops);
    } else {
        step_dragnier_late(h, ops);
    }
}

} // namespace bof3::domain::scenario::dragnier_surface
