#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::mine_dragon {

inline constexpr u32 kMsgMineDragon = 18u;

struct MineDragonOps {
    void (*prepare_camera_scroll)(void* user){};
    u8 (*camera_moving)(void* user){};
    void (*snap_party_and_advance)(void* user){};
    void (*spawn_dragon_actor)(void* user, u8 slot){};
    void (*decrescendo_current_bgm)(void* user, i32 level, i32 ticks){};
    void (*stop_current_bgm)(void* user){};
    void (*load_archive_blocking)(void* user, u32 slot_id){};
    void (*spawn_dragon_end_actor)(void* user, u8 slot){};
    void (*set_found_gene_flag)(void* user, u32 bit){};
};

inline void step_mine_dragon_early(Host& h, const MineDragonOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->clear_all();
        h.setup_party(h.user, 6);
        ops.prepare_camera_scroll(h.user);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        if (ops.camera_moving(h.user) == 0u) {
            ops.snap_party_and_advance(h.user);
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 5u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_dragon_actor(h.user, slot);
            }
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 6u) {
            h.cursor->timer = 32u;
            h.cursor->sub_step = 4u;
            ops.decrescendo_current_bgm(h.user, static_cast<i32>(kBgmCueLevel), 0x20);
        }
        break;
    case 4u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.battle_encounter(h.user, 0x1C8000, 0x418000, 0x20);
            ops.stop_current_bgm(h.user);
            h.cursor->sub_step = 5u;
        }
        break;
    }
    case 5u:
        if (h.vars->bytes[0] == 0x0Bu) {
            h.cursor->timer = 97u;
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->timer = 32u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 7u;
        }
        break;
    }
    default:
        break;
    }
}

inline void step_mine_dragon_mid(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 7u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->sub_step = 8u;
        }
        break;
    }
    case 8u:
        h.play_se(h.user, area_se(0x0Au));
        h.cursor->sub_step = 9u;
        break;
    case 9u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 10u;
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 0x17u) {
            h.set_area_draw_flags(h.user, 0u);
            h.bgm_pause(h.user, 0x6C);
            wait_message(h, kMsgMineDragon, 11u);
        }
        break;
    case 11u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.bgm_resume(h.user, 0x6C);
            h.play_se(h.user, area_se(0x0Bu));
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.vars->bytes[0] == 0x19u) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleDragonZombie));
            h.cursor->sub_step = 13u;
        }
        break;
    default:
        break;
    }
}

inline void step_mine_dragon_late(Host& h, const MineDragonOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 14u:
        ops.load_archive_blocking(h.user, kArchiveA108Se2);
        h.setup_party(h.user, 7);
        h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        h.cursor->sub_step = 15u;
        break;
    case 15u:
        if (h.vars->bytes[0] == 0x23u) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_dragon_end_actor(h.user, slot);
            }
            h.cursor->timer = 60u;
            h.cursor->sub_step = 16u;
        }
        break;
    case 16u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.bgm_play(h.user, 0x6D, static_cast<i32>(kBgmCueLevel), 0x10);
            h.cursor->timer = 10u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 17u;
        }
        break;
    }
    case 17u: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->sub_step = 18u;
        }
        break;
    }
    case 18u:
        if (h.vars->bytes[0] == 0u) {
            ops.set_found_gene_flag(h.user, 3u);
            ops.set_found_gene_flag(h.user, 0x10u);
            h.set_flag(h.user, 4u);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            return_to_start(h);
        }
        break;
    default:
        break;
    }
}

inline void step_mine_dragon(Host& h, const MineDragonOps& ops) noexcept {
    if (h.cursor->sub_step <= 6u) {
        step_mine_dragon_early(h, ops);
    } else if (h.cursor->sub_step <= 12u) {
        step_mine_dragon_mid(h);
    } else {
        step_mine_dragon_late(h, ops);
    }
}

} // namespace bof3::domain::scenario::mine_dragon
