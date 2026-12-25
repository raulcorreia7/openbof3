#pragma once

#include <bof3/domain/scenario/gisshan_camp.hpp>
#include <bof3/domain/scenario/parch_shisu.hpp>
#include <bof3/domain/scenario/runtime.hpp>
#include <bof3/domain/scenario/shisu_voyage.hpp>
#include <bof3/types.hpp>

#include <array>

namespace bof3::story::early_adult {

// Reuses domain::scenario::{shisu_voyage, parch_shisu, gisshan_camp} directly without duplication.
inline constexpr i32 kScena11Id = 11;

inline constexpr u16 kAreaCafe = 68u;
inline constexpr u16 kAreaLegendaryMarinerHut = 101u;
inline constexpr u16 kAreaSteelBeachMap = 121u;
inline constexpr u16 kAreaParch = domain::scenario::kAreaParch;
inline constexpr u16 kAreaZigBoat = domain::scenario::kAreaZigBoat;
inline constexpr u16 kAreaZigBoatArrival = domain::scenario::kAreaZigBoatArrival;

inline constexpr u32 kBattleGisshan = domain::scenario::kBattleGisshan;

inline constexpr u8 kCharPecoId = 6u;
inline constexpr u32 kFlagBeachArrived = 0u;
inline constexpr u32 kFlagShisuTalked = 6u;
inline constexpr u32 kFlagCafeDone = 7u;
inline constexpr u32 kFlagShisuCooked = 9u;
inline constexpr u32 kFlagParchIntro = 0x0Au;
inline constexpr u32 kFlagParchSuccessMid = 0x0Bu;
inline constexpr u32 kFlagParchSuccessDone = 0x0Cu;
inline constexpr u32 kFlagMarinerVoyage = 0x0Eu;

inline constexpr u32 kMsgHorseradishFound = 0u;
inline constexpr u32 kMsgShalySeedFound = 66u;
inline constexpr u32 kShalySeedRewardCount = 9u;
inline constexpr u32 kHorseradishRewardCount = 1u;

inline constexpr std::array<u8, 16> kTreeDropModes{
    0u, 0u, 2u, 2u, 2u, 4u, 4u, 4u, 5u, 5u, 5u, 5u, 5u, 5u, 5u, 5u,
};

enum class ShisuStep : i8 {
    Idle = 0,
    BoatVoyage = 1,
    BoatArrival = 2,
    ShisuIngredients = 3,
    IngredientHunt = 4,
    Cafe = 5,
    ParchShisu = 6,
    MarinerVoyage = 8,
    VoyageEnd = 9,
};

enum class TreeDropOutcome : u8 {
    Empty = 0,
    CaterpillarSting = 2,
    ShalySeed = 5,
};

struct ShisuChapterOps {
    domain::scenario::shisu_voyage::BoatOps boat{};
    domain::scenario::shisu_voyage::ShisuOps shisu{};
    domain::scenario::parch_shisu::ParchOps parch{};

    u32 (*roll_tree_drop)(void* user){};
    u8 (*add_item)(void* user, u32 category, u32 item_id, u32 count){};
    void (*damage_peco_hp)(void* user, u16 amount){};
    void (*set_camera_offset_z_half_delta)(void* user, i32 delta){};
    u8 (*camera_moving)(void* user){};
    void (*spawn_typed_actor)(void* user, u8 slot, u8 actor_type){};
    void (*spawn_cam_spec)(void* user, u8 slot, const domain::scenario::SpawnCameraSpec& spec){};
};

// Pure drop roll table matching scena11 g_SceneTreeDropModes.
[[nodiscard]] TreeDropOutcome RollTreeDrop(u32 roll_index) noexcept;

// Pure arrival check matching scena11 Scene_Scenario11TestArriveTrigger (returns sub_step 0, 0x32, or 0x3C).
[[nodiscard]] bool CheckShisuBeachArrive(u16 area_id, i32 tile_y) noexcept;
[[nodiscard]] u8 EvaluateBeachArriveSubStep(u8 facing, u64 flags) noexcept;

// Direct reuse wrappers for Gisshan camp / Urkan camp.
void StepGisshanCampBattle(domain::scenario::Host& host,
                           const domain::scenario::gisshan_camp::GisshanOps& ops) noexcept;
void StepUrkanCampScene(domain::scenario::Host& host) noexcept;

// Advances active SCENA11 step, delegating voyage, Shisu cooking, and Parch delivery to domain::scenario.
void StepShisuChapter(domain::scenario::Host& host, const ShisuChapterOps& ops) noexcept;

} // namespace bof3::story::early_adult
