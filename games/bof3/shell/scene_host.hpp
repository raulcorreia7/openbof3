#pragma once

// std::variant scene host (bof3::shell::ShellHost) replacing monolithic bof3_slice,
// orphaned bof3_story, and Game::ScreenState god-struct for game.so.
// Connects all 10 domain modules + Act 1 overlays with complete <50 ms WorldSnapshot hot-reload.

#include <bof3/battle/combat_resolver.hpp>
#include <bof3/battle/command_ring.hpp>
#include <bof3/battle/turn_scheduler.hpp>
#include <bof3/core/area_cache.hpp>
#include <bof3/core/flag_bank.hpp>
#include <bof3/core/game_rand.hpp>
#include <bof3/core/play_clock.hpp>
#include <bof3/core/precision.hpp>
#include <bof3/core/tick_cadence.hpp>
#include <bof3/dialogue/dialogue_box.hpp>
#include <bof3/field/field_controller.hpp>
#include <bof3/menu/camp_menu.hpp>
#include <bof3/menu/camp_scene.hpp>
#include <bof3/menu/inn_controller.hpp>
#include <bof3/menu/shop_controller.hpp>
#include <bof3/minigames/fairy_village_controller.hpp>
#include <bof3/minigames/fishing_controller.hpp>
#include <bof3/minigames/menu_overlay_helpers.hpp>
#include <bof3/modding/rule_pipelines.hpp>
#include <bof3/overlays/area/area_adult.hpp>
#include <bof3/overlays/area/area_childhood.hpp>
#include <bof3/overlays/area/area_program.hpp>
#include <bof3/overlays/battle/batl_overlays.hpp>
#include <bof3/overlays/bmagic/bmagic_act1.hpp>
#include <bof3/overlays/bmagic/bmagic_program.hpp>
#include <bof3/overlays/boss/boss001.hpp>
#include <bof3/overlays/boss/boss_program.hpp>
#include <bof3/overlays/scenario/scena_adult.hpp>
#include <bof3/overlays/scenario/scena_childhood.hpp>
#include <bof3/overlays/scenario/scenario_program.hpp>
#include <bof3/overlays/title/title_overlay.hpp>
#include <bof3/party/dragon.hpp>
#include <bof3/party/equipment.hpp>
#include <bof3/party/masters.hpp>
#include <bof3/party/progression.hpp>
#include <bof3/save/world_snapshot.hpp>
#include <bof3/script/actor_script_vm.hpp>
#include <bof3/script/setup_stream_vm.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/ui/bitmap_font.hpp>
#include <bof3/ui/view_model_snapshot.hpp>
#include <bof3/ui/window_chrome.hpp>
#include <bof3/worldmap/world_map_controller.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/world.hpp>
#include <openbof/contract.hpp>

#include <entt/entity/registry.hpp>
#include <memory>
#include <variant>
#include <vector>

namespace bof3 {
class Game;
}

namespace bof3::shell {

using namespace ::core;

inline constexpr u32 kShellStateSchemaVersion = 2u;
inline constexpr u16 kDaunaMineAreaId = 24u;

struct TitleScene {
    overlays::title::TitleOverlay overlay{};
    overlays::title::TitleConfigOptions config{};
};

struct FieldScene {
    u16 area_id = kDaunaMineAreaId;
    Str area_slug{"area024"};
    field::FieldController controller{};
    dialogue::DialogueBox dialogue_box{};
    script::SetupStreamVM setup_vm{};
    script::ActorScriptVM actor_vm{};
};

struct BattleScene {
    u16 encounter_id = 0u;
    bool scripted = false;
    u8 escape_attempts = 0u;
    battle::FormationId formation = battle::FormationId::Normal;
    battle::TurnScheduler scheduler{};
    battle::CommandRing ring{};
    battle::CombatResolver resolver{};
    overlays::boss::Boss001EncounterState boss001{};
    overlays::bmagic::BMagicExecutionState active_magic{};
    overlays::bmagic::PsxPrimEmitter prim_emitter{};
    std::vector<entt::entity> enemies{};
    std::vector<Enemy> enemy_defs{};
    std::vector<std::pair<entt::entity, CommandChoice>> committed{};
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
    worldmap::WorldMapController controller{};
};

struct FishingScene {
    u32 spot_index = 0u;
    minigames::FishingController controller{};
};

struct FairyVillageScene {
    minigames::CommuZone zone = minigames::CommuZone::VillageHub;
    minigames::FairyVillageController controller{};
};

using SceneVariant = std::variant<TitleScene, FieldScene, BattleScene, CampSceneState, MenuScene, InnScene, ShopScene,
                                  WorldMapScene, FishingScene, FairyVillageScene>;

enum class SceneKind : u8 {
    Title = 0,
    Field = 1,
    Battle = 2,
    Camp = 3,
    Menu = 4,
    Inn = 5,
    Shop = 6,
    WorldMap = 7,
    Fishing = 8,
    FairyVillage = 9,
};

class ShellHost {
public:
    ShellHost();
    ~ShellHost();
    ShellHost(const ShellHost&) = delete;
    ShellHost& operator=(const ShellHost&) = delete;
    ShellHost(ShellHost&&) = delete;
    ShellHost& operator=(ShellHost&&) = delete;

    bool Load(const openbof::HostServiceTable* services, bool is_reload);
    void Quiesce(const openbof::HostServiceTable* services, bool is_reload) noexcept;
    void Unload(const openbof::HostServiceTable* services, bool is_reload) noexcept;
    void Tick(const openbof::HostServiceTable* services, f64 dt);
    void RenderExtract(const openbof::HostServiceTable* services, f64 alpha) const;

    // Complete WorldSnapshot hot-reload serialization (<50 ms mid-battle F5 round-trip).
    [[nodiscard]] usize Serialize(std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool Deserialize(ByteSpan bytes);

    // Explicit typed scene transitions (zero god-struct flags).
    void EnterTitle(const io::Vfs* vfs = nullptr);
    void EnterField(u16 area_id, StrView area_slug, Vec3 spawn_pos = {12.0f, 0.0f, 12.0f});
    void EnterBattle(u16 encounter_id, Span<const Enemy> enemies, bool scripted = false);
    void EnterCamp(u16 return_area_id, const FieldMap* camp_map = nullptr,
                   Span<const menu::MasterDollEntry> unlocked_masters = {});
    void EnterMenu(menu::CampMenuTab tab = menu::CampMenuTab::Item, bool in_dungeon = false);
    void EnterInn(const menu::InnOffer& offer);
    void EnterShop(u32 store_index, const GameContent& content, const menu::ShopConfig& cfg = {});
    bool EnterWorldMap(u16 world_area_id, const FieldMap* field_map, const WorldMapContent* content,
                       u16 return_from_area = 0u);
    bool EnterFishing(u32 spot_index, const bof3::core::CatalogView* catalog = nullptr);
    void EnterFairyVillage(minigames::CommuZone zone = minigames::CommuZone::VillageHub,
                           const bof3::core::CatalogView* catalog = nullptr);

    [[nodiscard]] const overlays::ProgramRegistry<overlays::ScenarioProgram>& Scenarios() const noexcept {
        return m_scenarios;
    }
    [[nodiscard]] const overlays::ProgramRegistry<overlays::AreaProgram>& Areas() const noexcept { return m_areas; }
    [[nodiscard]] const overlays::ProgramRegistry<overlays::bmagic::BMagicProgram>& BMagic() const noexcept {
        return m_bmagic;
    }
    [[nodiscard]] const overlays::ProgramRegistry<overlays::boss::BossOverlayProgram>& Bosses() const noexcept {
        return m_bosses;
    }

    [[nodiscard]] SceneKind ActiveSceneKind() const noexcept;
    [[nodiscard]] SceneVariant& ActiveScene() noexcept { return m_scene; }
    [[nodiscard]] const SceneVariant& ActiveScene() const noexcept { return m_scene; }

    [[nodiscard]] entt::registry& Registry() noexcept { return m_world.Registry(); }
    [[nodiscard]] const entt::registry& Registry() const noexcept { return m_world.Registry(); }
    [[nodiscard]] systems::PartyRoster& Roster() noexcept { return m_roster; }
    [[nodiscard]] const systems::PartyRoster& Roster() const noexcept { return m_roster; }
    [[nodiscard]] systems::Inventory& Inventory() noexcept { return m_inventory; }
    [[nodiscard]] const systems::Inventory& Inventory() const noexcept { return m_inventory; }
    [[nodiscard]] bof3::core::FlagBank& Flags() noexcept { return m_flags; }
    [[nodiscard]] const bof3::core::FlagBank& Flags() const noexcept { return m_flags; }
    [[nodiscard]] bof3::core::GameRand& Rng() noexcept { return m_game_rand; }
    [[nodiscard]] const bof3::core::GameRand& Rng() const noexcept { return m_game_rand; }
    [[nodiscard]] bof3::core::PlayClock::State& Clock() noexcept { return m_play_clock; }
    [[nodiscard]] const bof3::core::PlayClock::State& Clock() const noexcept { return m_play_clock; }
    [[nodiscard]] const Str& HeroName() const noexcept { return m_hero_name; }
    [[nodiscard]] u64 TickCount() const noexcept { return m_tick_count; }
    [[nodiscard]] u64 ReloadCount() const noexcept { return m_reload_count; }

    void SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept;
    void SetPrecisionMode(bof3::core::QuantizationMode mode) noexcept {
        SetPrecisionPolicy(bof3::core::PrecisionPolicy{mode});
    }
    [[nodiscard]] bool SetPrecisionFromName(StrView name) noexcept;
    [[nodiscard]] bof3::core::PrecisionPolicy Precision() const noexcept { return m_precision; }
    [[nodiscard]] bof3::core::QuantizationMode PrecisionMode() const noexcept { return m_precision.mode; }

    [[nodiscard]] save::WorldSnapshot CaptureSnapshot() const;
    bool RestoreSnapshot(const save::WorldSnapshot& snap);

private:
    void RegisterAllOverlays();
    void EnsureDefaultParty();
    void StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f64 fixed_dt);

    sim::SimWorld m_world{};
    sim::EventBus m_bus{};
    sim::DeterministicRng m_battle_rng{0x19970911ULL, sim::RngMode::Original};
    bof3::core::GameRand m_game_rand{0x19970911u, bof3::core::RngPolicy::RetailClassic};
    bof3::core::PlayClock::State m_play_clock{};
    bof3::core::PrecisionPolicy m_precision{bof3::core::QuantizationMode::RetailParity};
    bof3::core::TickCadence m_cadence{bof3::core::TickMode::Gameplay30Hz};
    bof3::core::FlagBank m_flags{};
    bof3::core::AreaCache m_area_cache{};
    bof3::party::MasterRoster m_masters{};
    bof3::party::DragonCatalog m_dragons{};
    overlays::ProgramRegistry<overlays::ScenarioProgram> m_scenarios{};
    overlays::ProgramRegistry<overlays::AreaProgram> m_areas{};
    overlays::ProgramRegistry<overlays::bmagic::BMagicProgram> m_bmagic{};
    overlays::ProgramRegistry<overlays::boss::BossOverlayProgram> m_bosses{};

    systems::PartyRoster m_roster{};
    systems::Inventory m_inventory{};
    Str m_hero_name{"Ryu"};
    u64 m_tick_count = 0u;
    u64 m_save_count = 0u;
    u64 m_reload_count = 0u;
    u32 m_chapter = 0u;
    u32 m_prev_buttons = 0u;
    const GameContent* m_content = nullptr;
    std::unique_ptr<bof3::Game> m_client_runtime{};

    SceneVariant m_scene{std::in_place_type<TitleScene>};
};

} // namespace bof3::shell
