#pragma once

#include <bof3/domain/scenario/momo_tower.hpp>
#include <bof3/domain/scenario/ogre_road.hpp>
#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/types.hpp>

namespace bof3::story::early_adult {

// Note: in bof3-decomp, Ogre Road / Weretiger lives in scena08 step 6 and is
// delegated via StepWeretigerAmbush -> domain::scenario::ogre_road::StepOgreRoad.
// Scenario 09 itself covers Adult Wyndia, Plant/Yggdrasil, Hidden Factory, and Momo's Tower.
inline constexpr i32 kScena09Id = 9;

inline constexpr u16 kAreaWyndiaLower = domain::scenario::kAreaWyndiaLower;
inline constexpr u16 kAreaWyndiaCastle = domain::scenario::kAreaWyndiaCastle;
inline constexpr u16 kAreaWyndiaCastleBasement = 41u;
inline constexpr u16 kAreaWyndiaWorldMap = 45u;
inline constexpr u16 kAreaPlant = 49u;
inline constexpr u16 kAreaDurandal = 59u;
inline constexpr u16 kAreaWyndiaBasementTeleporter = 100u;
inline constexpr u16 kAreaHiddenFactoryEntrance = 117u;
inline constexpr u16 kAreaHiddenFactoryRooms = 118u;
inline constexpr u16 kAreaHiddenFactoryHugeSlug = domain::scenario::kAreaHiddenFactoryHugeSlug;

inline constexpr u32 kBattleHugeSlug = 53u;
inline constexpr u32 kBattleShroom = domain::scenario::kBattleShroom;

inline constexpr u8 kCharGarr = 2u;
inline constexpr u8 kCharMomo = 5u;
inline constexpr u8 kCharPeco = 6u;

inline constexpr u32 kFlagPlantArrived = 2u;
inline constexpr u32 kFlagPlantDone = 3u;
inline constexpr u32 kFlagPlantTalkDone = 4u;
inline constexpr u32 kFlagConsole1 = 0x0Cu;
inline constexpr u32 kFlagConsole2 = 0x0Du;
inline constexpr u32 kFlagConsole3 = 0x0Eu;
inline constexpr u32 kFlagConsole4 = 0x0Fu;
inline constexpr u32 kFlagConsole5 = 0x10u;
inline constexpr u32 kFlagConsole6 = 0x11u;
inline constexpr u32 kFlagFactorySlugIntro = 0x12u;
inline constexpr u32 kFlagFactoryRoomsDone = 0x13u;
inline constexpr u32 kFlagFactoryBossDone = 0x17u;
inline constexpr u32 kFlagTerm1 = 0x18u;
inline constexpr u32 kFlagTerm2 = 0x19u;
inline constexpr u32 kFlagTerm3 = 0x1Au;
inline constexpr u32 kFlagTerm4 = 0x1Bu;
inline constexpr u32 kFlagTerm5 = 0x1Cu;
inline constexpr u32 kFlagConsole4Ready = 0x1Du;
inline constexpr u32 kFlagFactoryShroomIntro = 0x1Eu;
inline constexpr u32 kFlagPlantClear = 0x25u;
inline constexpr u32 kFlagFactoryExitDone = 0x2Cu;
inline constexpr u32 kFlagWyndiaEscapeDone = 0x2Du;
inline constexpr u32 kFlagPlantCampDone = 0x2Eu;
inline constexpr u32 kFlagWyndiaLowerDone = 0x2Fu;
inline constexpr u32 kFlagWyndiaCastleDone = 0x30u;
inline constexpr u32 kFlagReiLockDone = 0x33u;
inline constexpr u32 kFlagCastleBasementOpen = 0x38u;
inline constexpr u32 kFlagTeleporterDone = 0x39u;
inline constexpr u32 kFlagDurandalDone = 0x3Au;
inline constexpr u32 kFlagPowerSwitch = 0x3Du;

inline constexpr u32 kMsgFactorySlugGarr = 48u;
inline constexpr u32 kMsgFactorySlugRei = 47u;

enum class OgreRoadChapterStep : i8 {
    Idle = 0,
    EygnockRoad = 1,
    PlantArrival = 2,
    YggdrasilMeet = 3,
    PlantSwitches = 4,
    PlantTalk = 5,
    FactoryConsoles = 6,
    FactoryRooms = 7,
    FactorySlug = 8,
    FactoryBoss = 9,
    CastleTalk = 10,
    AngelTower = 11,
    PlantCamp = 14,
    WyndiaEscape = 15,
    RhapalaGate = 16,
};

struct FactoryPuzzleAction {
    bool triggered = false;
    OgreRoadChapterStep step = OgreRoadChapterStep::Idle;
    u8 sub_step = 0u;
    bool set_flag = false;
    u32 flag_bit = 0u;
    u8 area_scene_mode = 0u;
    bool set_scene_mode = false;
    bool play_se = false;
    bool clear_var0 = false;
};

struct OgreRoadChapterOps {
    domain::scenario::momo_tower::FactoryOps factory{};

    u8 (*area_walk_flags)(void* user){};
    u8 (*camera_moving)(void* user){};
    void (*set_area_scene_mode)(void* user, u8 mode){};
    void (*set_scenario2_flag)(void* user, u32 bit){};
    void (*clear_scenario2_flag)(void* user, u32 bit){};
    void (*set_event_flag)(void* user, u32 bit){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 actor_type){};
    void (*spawn_cam_spec)(void* user, u8 slot, const domain::scenario::SpawnCameraSpec& spec){};
    u8 (*active_cam_slot)(void* user){};
    void (*set_active_cam_slot)(void* user, u8 slot){};
    u8 (*spawned_flags)(void* user, u8 slot){};
    u8 (*has_party_member)(void* user, u8 char_id){};
};

// Pure Hidden Factory console, door, terminal, power switch, and gate evaluators.
[[nodiscard]] FactoryPuzzleAction EvaluateFactoryConsole(u8 lead_char_id, u8 console_index, u64 flags) noexcept;
[[nodiscard]] FactoryPuzzleAction EvaluateFactoryDoor(u8 lead_char_id, bool upper_door, u64 flags) noexcept;
[[nodiscard]] FactoryPuzzleAction ToggleFactoryPowerSwitch(u64& flags) noexcept;
[[nodiscard]] FactoryPuzzleAction ReadFactoryTerminal(u8 terminal_index, u64& flags) noexcept;
[[nodiscard]] FactoryPuzzleAction CheckFactoryExit(u64 flags) noexcept;
[[nodiscard]] FactoryPuzzleAction CheckReiLock(u8 lead_char_id, u64 flags) noexcept;

// Delegates Ogre Road / Weretiger ambush directly to domain::scenario::ogre_road::StepOgreRoad.
void StepWeretigerAmbush(domain::scenario::Host& host, const domain::scenario::ogre_road::OgreOps& ops) noexcept;

// Advances active SCENA09 step, reusing domain::scenario::momo_tower for factory boss and camp.
void StepOgreRoadChapter(domain::scenario::Host& host, const OgreRoadChapterOps& ops) noexcept;

} // namespace bof3::story::early_adult
