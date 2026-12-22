#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::gisshan_camp {

inline constexpr usize kVolcanoSpawnCount = 12u;

struct GisshanOps {
    void (*spawn_lead_indicator)(void* user, u8 slot){};
    void (*set_member0_param)(void* user, u8 slot){};
    u8 (*member0_param)(void* user){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    void (*spawn_volcano_pillar)(void* user, u8 slot){};
    void (*spawn_camera_current_z)(void* user, u8 slot, i32 angle_x, u8 layer){};
    void (*spawn_volcano_rocks)(void* user, u16 timer){};
};

inline void step_gisshan_battle_late(Host& h, const GisshanOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 6u:
        if (h.vars->bytes[0] == 0x0Cu) {
            h.cursor->sub_step = 7u;
        }
        break;
    case 7u:
        if (h.vars->bytes[0] == 0x0Du) {
            h.cursor->timer = 0u;
            h.cursor->sub_step = 8u;
        }
        break;
    case 8u:
        if (h.vars->bytes[0] == 0x0Eu) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_camera_current_z(h.user, slot, -0x2AA, 0x90u);
                h.cursor->sub_step = 9u;
            }
        }
        ops.spawn_volcano_rocks(h.user, h.cursor->timer);
        h.cursor->timer = static_cast<u16>(h.cursor->timer + 1u);
        break;
    case 9u:
        if (h.vars->bytes[0] == 0x0Fu) {
            h.bgm_play(h.user, 0x5E, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->timer = 0u;
            h.cursor->sub_step = 10u;
            break;
        }
        ops.spawn_volcano_rocks(h.user, h.cursor->timer);
        h.cursor->timer = static_cast<u16>(h.cursor->timer + 1u);
        break;
    case 10u:
        if (h.vars->bytes[0] == 0x12u) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleGisshan));
            h.cursor->sub_step = 11u;
        }
        break;
    case 12u:
        h.set_flag(h.user, 3u);
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        return_to_start(h);
        break;
    default:
        break;
    }
}

inline void step_gisshan_battle(Host& h, const GisshanOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u: {
        const u8 slot = h.find_free_spawned(h.user);
        ops.set_member0_param(h.user, slot);
        if (slot != kSlotNone) {
            ops.spawn_lead_indicator(h.user, slot);
            h.cursor->sub_step = 1u;
        }
        break;
    }
    case 1u:
        if ((ops.spawned_flags(h.user, ops.member0_param(h.user)) & kActorInUse) == 0u) {
            h.vars->bytes[0] = 1u;
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 2u) {
            h.battle_encounter(h.user, tile_coord(74), tile_coord(34), 0x1E);
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 9u) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x0Au) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_volcano_pillar(h.user, slot);
                h.cursor->timer = 140u;
                h.cursor->sub_step = 5u;
            }
        }
        break;
    case 5u:
        if (h.cursor->timer == 0u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_camera_current_z(h.user, slot, -0x33E, 0xA0u);
                h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
                h.play_se(h.user, area_se(5u));
                h.cursor->sub_step = 6u;
            }
        } else {
            h.cursor->timer = static_cast<u16>(h.cursor->timer - 1u);
        }
        break;
    default:
        step_gisshan_battle_late(h, ops);
        break;
    }
}

inline void step_urkan_camp(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), 0x120000, 0x180000, kFacingUp);
        h.set_prev_selection(h.user, 0x4Du);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (h.window_busy(h.user) == 0u) {
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 9u) {
            h.set_flag(h.user, 7u);
            h.area_change(h.user, static_cast<i32>(kAreaUrkanTapaWorldMap), 0x350000, 0x230000, kFacingRight);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::domain::scenario::gisshan_camp
