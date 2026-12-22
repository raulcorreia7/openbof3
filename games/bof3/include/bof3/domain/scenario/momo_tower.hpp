#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::momo_tower {

inline constexpr u32 kMsgFactoryA = 75u;
inline constexpr u32 kMsgFactoryB = 76u;

struct FactoryOps {
    u8 (*member2_field_mode)(void* user){};
    void (*spawn_slug_actor)(void* user, u8 slot){};
};

inline void step_factory_prompts(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 20u:
        wait_message(h, kMsgFactoryA, 21u);
        break;
    case 21u:
        if (h.game_request(h.user) == kRequestMessage) {
            break;
        }
        if (h.vars->bytes[0] != 0x0Au) {
            h.clear_script(h.user);
            return_to_start(h);
            break;
        }
        h.setup_party(h.user, 8);
        h.cursor->sub_step = 22u;
        break;
    case 22u:
        if (h.vars->bytes[0] == 0x19u) {
            h.set_flag(h.user, 0x2Cu);
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    case 30u:
        wait_message(h, kMsgFactoryB, 31u);
        break;
    case 31u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_factory_boss_exit(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.cursor->sub_step = 6u;
            h.set_flag(h.user, 0x1Eu);
            h.area_change(h.user, static_cast<i32>(kAreaHiddenFactoryHugeSlug), 0xA8000, 0xB0000,
                          kAreaEntryLoad | kFacingLeft);
            h.set_prev_selection(h.user, 0x61u);
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 1u) {
            h.set_ui_mode(h.user, kUiSlowFadeIn);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.play_se(h.user, area_se(12u));
            h.cursor->sub_step = 7u;
        }
        break;
    case 7u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 2u;
            h.cursor->sub_step = 8u;
        }
        break;
    case 8u:
        if (h.vars->bytes[0] == 0x0Eu) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        step_factory_prompts(h);
        break;
    }
}

inline void step_factory_boss(Host& h, const FactoryOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (ops.member2_field_mode(h.user) != 3u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
            h.setup_party(h.user, 5);
            h.start_scroll(h.user, 1);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 2u) {
            h.setup_party(h.user, 6);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x25u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_slug_actor(h.user, slot);
            }
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x28u) {
            h.battle_encounter(h.user, 0xE8000, 0xE8000, 0x36);
            h.battle_scripted(h.user, static_cast<i32>(kBattleShroom));
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        if (h.vars->bytes[0] == 0x32u) {
            h.vars->bytes[0] = 0u;
            h.setup_party(h.user, 9);
            h.set_ui_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = 5u;
        }
        break;
    default:
        step_factory_boss_exit(h);
        break;
    }
}

inline void step_plant_camp(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.cursor->sub_step = 1u;
        h.area_change(h.user, static_cast<i32>(kAreaCampBeforeAngelTower), tile_half_coord(61), tile_coord(11),
                      kAreaEntryLoad | kFacingDown);
        break;
    case 1u:
        if (h.vars->bytes[0] == 0x0Fu) {
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.rebuild_party(h.user);
            h.xa_start(h.user, 0, 1);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            if (h.xa_idle(h.user) != 0u) {
                h.cursor->sub_step = 3u;
            }
        }
        break;
    case 3u:
        h.cursor->sub_step = 4u;
        h.area_change(h.user, static_cast<i32>(kAreaMomoTowerWorldMap), tile_coord(41), tile_coord(50),
                      kFacingDownRight);
        break;
    case 4u:
        h.set_flag(h.user, 0x2Eu);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ 0x0Eu));
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        return_to_start(h);
        break;
    default:
        break;
    }
}

} // namespace bof3::domain::scenario::momo_tower
