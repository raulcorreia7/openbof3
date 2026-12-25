#pragma once

// [bof3:adult_mine.dragon] Source: SCENA08 (emi/scenario/scena08/00 :: Scene_CheckAdultStep)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::mine_dragon {

inline constexpr u32 kMsgMineDragon = 18u;

inline constexpr u8 kSubDragonSpawn = 3u;
inline constexpr u8 kSubDragonFadeWait = 4u;
inline constexpr u8 kSubDragonCue0B = 5u;
inline constexpr u8 kSubDragonWait97 = 6u;
inline constexpr u8 kSubDragonWait32 = 7u;
inline constexpr u8 kSubDragonRoarSe = 8u;
inline constexpr u8 kSubDragonWaitWindow = 9u;
inline constexpr u8 kSubDragonMsg = 10u;
inline constexpr u8 kSubDragonMsgDone = 11u;
inline constexpr u8 kSubDragonBattle = 12u;
inline constexpr u8 kSubDragonPostLoad = 14u;
inline constexpr u8 kSubDragonSpawnEnd = 15u;
inline constexpr u8 kSubDragonEndBgm = 16u;
inline constexpr u8 kSubDragonEndDelay = 17u;
inline constexpr u8 kSubDragonFinish = 18u;

inline constexpr i32 kDragonPresetStart = 6;
inline constexpr i32 kDragonPresetEnd = 7;
inline constexpr u16 kDragonWaitTicksShort = 32u;
inline constexpr u16 kDragonWaitTicksLong = 97u;
inline constexpr u16 kDragonEndWaitTicks = 60u;
inline constexpr u16 kDragonEndDelayTicks = 10u;
inline constexpr i32 kDragonFadeTicks = 0x20;
inline constexpr i32 kDragonEncounterX = 0x1C8000;
inline constexpr i32 kDragonEncounterY = 0x418000;
inline constexpr i32 kEncounterDragon = 0x20;
inline constexpr u32 kSeDragonRoarA = 0x0Au;
inline constexpr u32 kSeDragonRoarB = 0x0Bu;
inline constexpr i32 kBgmDragonPause = 0x6C;
inline constexpr i32 kBgmDragonEnd = 0x6D;
inline constexpr i32 kBgmDragonEndShape = 0x10;
inline constexpr u32 kGeneDragonBitA = 3u;
inline constexpr u32 kGeneDragonBitB = 0x10u;
inline constexpr u32 kFlagMineDragonDone = 4u;

inline constexpr u8 kVarDragonCue5 = 5u;
inline constexpr u8 kVarDragonCue6 = 6u;
inline constexpr u8 kVarDragonCue0B = 0x0Bu;
inline constexpr u8 kVarDragonCue17 = 0x17u;
inline constexpr u8 kVarDragonCue19 = 0x19u;
inline constexpr u8 kVarDragonCue23 = 0x23u;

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

inline void StepMineDragonEarly(Host& h, const MineDragonOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->ClearAll();
        h.setup_party(h.user, kDragonPresetStart);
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
        if (h.vars->bytes[0] == kVarDragonCue5) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_dragon_actor(h.user, slot);
            }
            h.cursor->sub_step = kSubDragonSpawn;
        }
        break;
    case kSubDragonSpawn:
        if (h.vars->bytes[0] == kVarDragonCue6) {
            h.cursor->timer = kDragonWaitTicksShort;
            h.cursor->sub_step = kSubDragonFadeWait;
            ops.decrescendo_current_bgm(h.user, static_cast<i32>(kBgmCueLevel), kDragonFadeTicks);
        }
        break;
    case kSubDragonFadeWait: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.battle_encounter(h.user, kDragonEncounterX, kDragonEncounterY, kEncounterDragon);
            ops.stop_current_bgm(h.user);
            h.cursor->sub_step = kSubDragonCue0B;
        }
        break;
    }
    case kSubDragonCue0B:
        if (h.vars->bytes[0] == kVarDragonCue0B) {
            h.cursor->timer = kDragonWaitTicksLong;
            h.cursor->sub_step = kSubDragonWait97;
        }
        break;
    case kSubDragonWait97: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->timer = kDragonWaitTicksShort;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonWait32;
        }
        break;
    }
    default:
        break;
    }
}

inline void StepMineDragonMid(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case kSubDragonWait32: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->sub_step = kSubDragonRoarSe;
        }
        break;
    }
    case kSubDragonRoarSe:
        h.play_se(h.user, AreaSe(kSeDragonRoarA));
        h.cursor->sub_step = kSubDragonWaitWindow;
        break;
    case kSubDragonWaitWindow:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonMsg;
        }
        break;
    case kSubDragonMsg:
        if (h.vars->bytes[0] == kVarDragonCue17) {
            h.set_area_draw_flags(h.user, 0u);
            h.bgm_pause(h.user, kBgmDragonPause);
            WaitMessage(h, kMsgMineDragon, kSubDragonMsgDone);
        }
        break;
    case kSubDragonMsgDone:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.bgm_resume(h.user, kBgmDragonPause);
            h.play_se(h.user, AreaSe(kSeDragonRoarB));
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonBattle;
        }
        break;
    case kSubDragonBattle:
        if (h.vars->bytes[0] == kVarDragonCue19) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleDragonZombie));
            h.cursor->sub_step = kSubDragonPostLoad - 1u;
        }
        break;
    default:
        break;
    }
}

inline void StepMineDragonLate(Host& h, const MineDragonOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case kSubDragonPostLoad:
        ops.load_archive_blocking(h.user, kArchiveA108Se2);
        h.setup_party(h.user, kDragonPresetEnd);
        h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
        h.cursor->sub_step = kSubDragonSpawnEnd;
        break;
    case kSubDragonSpawnEnd:
        if (h.vars->bytes[0] == kVarDragonCue23) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) {
                ops.spawn_dragon_end_actor(h.user, slot);
            }
            h.cursor->timer = kDragonEndWaitTicks;
            h.cursor->sub_step = kSubDragonEndBgm;
        }
        break;
    case kSubDragonEndBgm: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.bgm_play(h.user, kBgmDragonEnd, static_cast<i32>(kBgmCueLevel), kBgmDragonEndShape);
            h.cursor->timer = kDragonEndDelayTicks;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = kSubDragonEndDelay;
        }
        break;
    }
    case kSubDragonEndDelay: {
        const u16 prev = h.cursor->timer;
        h.cursor->timer = static_cast<u16>(prev - 1u);
        if (prev == 0u) {
            h.cursor->sub_step = kSubDragonFinish;
        }
        break;
    }
    case kSubDragonFinish:
        if (h.vars->bytes[0] == 0u) {
            ops.set_found_gene_flag(h.user, kGeneDragonBitA);
            ops.set_found_gene_flag(h.user, kGeneDragonBitB);
            h.set_flag(h.user, kFlagMineDragonDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~kFlagScrollLock)));
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepMineDragon(Host& h, const MineDragonOps& ops) noexcept {
    if (h.cursor->sub_step <= kSubDragonWait97) {
        StepMineDragonEarly(h, ops);
    } else if (h.cursor->sub_step <= kSubDragonBattle) {
        StepMineDragonMid(h);
    } else {
        StepMineDragonLate(h, ops);
    }
}

} // namespace bof3::story::mine_dragon
