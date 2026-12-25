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

void StepMineDragonEarly(Host& h, const MineDragonOps& ops) noexcept;

void StepMineDragonMid(Host& h) noexcept;

void StepMineDragonLate(Host& h, const MineDragonOps& ops) noexcept;

void StepMineDragon(Host& h, const MineDragonOps& ops) noexcept;

} // namespace bof3::story::mine_dragon
