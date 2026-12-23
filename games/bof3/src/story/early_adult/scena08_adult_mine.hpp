#pragma once

#include <bof3/domain/scenario/mine_dragon.hpp>
#include <bof3/domain/scenario/ogre_road.hpp>
#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/types.hpp>

#include <span>

namespace bof3::story::early_adult {

inline constexpr i32 kScena08Id = 8;

inline constexpr u16 kAreaDaunaMineAdult = 1u;
inline constexpr u16 kAreaDaunaMineWorker = 2u;
inline constexpr u16 kAreaCedarWoodsHouseBalioSunder = 11u;
inline constexpr u16 kAreaCedarWoodsHouseAfter = 12u;
inline constexpr u16 kAreaFarm = 13u;
inline constexpr u16 kAreaDaunaMineGarr = 32u;
inline constexpr u16 kAreaOgreRoad = 35u;
inline constexpr u16 kAreaMikbaCheckpoint = 43u;
inline constexpr u16 kAreaMountLevett = 70u;
inline constexpr u16 kAreaDaunaWorldMap = 115u;

inline constexpr u32 kBattleMikba = 34u;
inline constexpr u32 kMineWagesZenny = 3000u;

inline constexpr u8 kItemPassport = 4u;
inline constexpr u8 kItemOldPassport = 0x0Eu;

inline constexpr u8 kRyuAdultSurpriseChance = 0x37u;
inline constexpr u8 kRyuAdultEvasion = 8u;
inline constexpr u8 kRyuAdultAccuracy = 0x64u;
inline constexpr u8 kNinaAdultEvasion = 0x0Cu;

inline constexpr u32 kFlagAwakeningCut = 0u;
inline constexpr u32 kFlagAwakeningDone = 1u;
inline constexpr u32 kFlagMineEntry = 3u;
inline constexpr u32 kFlagDragonZombieDone = 4u;
inline constexpr u32 kFlagMineWagesStarted = 5u;
inline constexpr u32 kFlagMineWagesPaid = 6u;
inline constexpr u32 kFlagMineDeparted = 7u;
inline constexpr u32 kFlagOgreRoadDone = 8u;
inline constexpr u32 kFlagMcNeilRestStarted = 9u;
inline constexpr u32 kFlagMcNeilRestDone = 11u;
inline constexpr u32 kFlagHouseMemoryCut = 0x0Cu;
inline constexpr u32 kFlagHouseMemoryDone = 0x0Du;
inline constexpr u32 kFlagHouseExitDone = 0x0Eu;
inline constexpr u32 kFlagManorVisitStarted = 0x0Fu;
inline constexpr u32 kFlagManorVisitDone = 0x10u;
inline constexpr u32 kFlagSynCityDone = 0x14u;
inline constexpr u32 kFlagMikbaDone = 0x15u;
inline constexpr u32 kFlagMountLevettSeen = 22u;
inline constexpr u32 kFlagHouseStep1 = 0x18u;
inline constexpr u32 kFlagHouseStep2 = 0x19u;
inline constexpr u32 kFlagHouseStep3 = 0x1Au;

inline constexpr u32 kMsgMineWagesWait = 36u;
inline constexpr u32 kMsgMikbaIntro = 9u;

enum class AdultMineStep : i8 {
    Idle = 0,
    Awakening = 1,
    EnterMine = 2,
    MineDragon = 3,
    MineWages = 4,
    MineDeparture = 5,
    OgreRoad = 6,
    McNeilRest = 7,
    HouseMemory = 8,
    ManorVisit = 9,
    SynCity = 10,
    MikbaFight = 11,
};

struct AdultMineTriggerResult {
    bool triggered = false;
    bool set_script_active = false;
    AdultMineStep step = AdultMineStep::Idle;
    u8 sub_step = 0u;
    u16 timer = 0u;
    bool has_flag_to_set = false;
    u32 flag_to_set = 0u;
    u32 sound_index = 0u;
};

struct AdultMineOps {
    domain::scenario::mine_dragon::MineDragonOps dragon{};
    domain::scenario::ogre_road::OgreOps ogre{};

    void (*promote_adult_party)(void* user){};
    void (*grant_zenny)(void* user, u32 amount){};
    u8 (*party_member_offscreen)(void* user, u8 slot){};
    void (*set_mine_entry_event)(void* user){};
    void (*set_area_scene_mode)(void* user, u8 mode){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 actor_type, u8 mode){};
    void (*setup_rei_reunion)(void* user){};
    void (*begin_formation_menu)(void* user){};
    void (*spawn_cam_spec)(void* user, u8 slot, const domain::scenario::SpawnCameraSpec& spec){};
    u8 (*active_cam_slot)(void* user){};
    void (*set_active_cam_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    u8 (*camera_moving)(void* user){};
    i32 (*saved_pos_x)(void* user){};
    i32 (*saved_pos_y)(void* user){};
    u16 (*area_id)(void* user){};
};

// Replaces retail passport vital item (4) with old passport (0x0E) across the buffer.
usize ReplacePassportWithOldPassport(std::span<u8> vital_item_ids) noexcept;

// Pure step and arrival trigger rules matching scena08 Scene_CheckAdultStep / Scene_CheckAdultArrive.
[[nodiscard]] AdultMineTriggerResult CheckAdultMineStep(u16 area_id, i32 tile_x, i32 tile_y, bool half_x,
                                                        bool flag_wages_paid, bool flag_mine_departed) noexcept;
[[nodiscard]] AdultMineTriggerResult CheckAdultMineArrive(u16 area_id, i32 tile_x, i32 tile_y, u8 facing, u64 flags,
                                                          i8 current_step) noexcept;

// Advances active SCENA08 step using existing mine_dragon and ogre_road pure rules.
void StepAdultMine(domain::scenario::Host& host, const AdultMineOps& ops) noexcept;

} // namespace bof3::story::early_adult
