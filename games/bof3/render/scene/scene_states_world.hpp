#pragma once

// Field, world map, minigame, and menu/title scene state structs.

#include <bof3/render/ui/title_overlay.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/camp_scene.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/field/dialogue_box.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/script/actor_script_vm.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>
#include <bof3/systems/world/map_controller.hpp>

#include "scene_types.hpp"

#include <limits>
#include <vector>

namespace bof3::scene {

struct TitleScene {
    ui::title::TitleOverlay overlay{};
    ui::title::TitleConfigOptions config{};
};

struct NpcRuntimeState {
    static constexpr u32 kInvalidPlacementIndex = std::numeric_limits<u32>::max();
    u32 placement_id = 0u;
    u32 placement_index = kInvalidPlacementIndex;
    Vec2 prev_position{0.0f, 0.0f};
    Vec2 position{0.0f, 0.0f};
    usize waypoint_index = 0u;
    f32 pause_timer = 0.0f;
    bool facing_left = true;
    bool reverse = false;
    script::ActorScriptState script_state{};
};

struct FieldScene {
    u16 area_id = kDaunaMineAreaId;
    Str area_slug{"area024"};
    field::FieldController controller{};
    dialogue::DialogueBox dialogue_box{};
    script::SetupStreamVM setup_vm{};
    script::ActorScriptVM actor_vm{};
    std::vector<NpcRuntimeState> npc_states{};
    std::vector<u32> placement_to_npc_state{};
    std::vector<u32> patrol_npc_indices{};
    std::vector<u32> script_npc_indices{};
    ::core::SmallVector<Vec3, field::kFieldPartyInlineCap> prev_party_pos{};
    ::core::SmallVector<Vec3, field::kFieldPartyInlineCap> curr_party_pos{};
    ::core::SmallVector<u8, field::kFieldPartyInlineCap> party_move_mode{};
    u32 active_music_zone_track = 0u;
    u32 active_encounter_rate = std::numeric_limits<u32>::max();
    usize setup_records_executed = 0u;
    u16 last_probe_tile_x = 0xFFFFu;
    u16 last_probe_tile_z = 0xFFFFu;
    FieldDialogueAction pending_dialogue_action = FieldDialogueAction::None;
    u32 pending_dialogue_param = 0u;
    i32 last_dialogue_choice = -1;
};

struct CampSceneState {
    u16 return_area_id = kDaunaMineAreaId;
    menu::CampScene scene{};
};

struct MenuScene {
    menu::CampMenu camp_menu{};
    menu::CampMenuConfig config{};
    bool in_dungeon = false;
};

struct InnScene {
    menu::InnController controller{};
};

struct ShopScene {
    menu::ShopController controller{};
};

struct WorldMapScene {
    u16 world_area_id = 16u;
    world::WorldMapController controller{};
};

struct FishingScene {
    u32 spot_index = 0u;
    field::FishingController controller{};
};

struct FairyVillageScene {
    field::CommuZone zone = field::CommuZone::VillageHub;
    usize fairy_cursor = 0u;
    field::FairyVillageController controller{};
};

struct CustomScenePlaceholder {};

} // namespace bof3::scene
