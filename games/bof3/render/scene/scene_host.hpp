#pragma once

// std::variant scene host (bof3::shell::ShellHost) running 100% natively on Wave 3-7 domain modules
// with zero dependency on legacy bof3::slice or bof3::story, and complete <50 ms WorldSnapshot hot-reload.

#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>
#include <bof3/systems/core/area_cache.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/core/tick_cadence.hpp>
#include <bof3/systems/field/dialogue_box.hpp>
#include <bof3/render/scene/area_presenter.hpp>
#include <bof3/systems/field/field_controller.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/camp_scene.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/menu_overlay_helpers.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/story/adult/area_adult.hpp>
#include <bof3/story/childhood/area_childhood.hpp>
#include <bof3/story/data/area_program.hpp>
#include <bof3/story/data/batl_overlays.hpp>
#include <bof3/story/childhood/bmagic_act1.hpp>
#include <bof3/story/data/bmagic_program.hpp>
#include <bof3/story/prologue/boss001.hpp>
#include <bof3/story/data/boss_program.hpp>
#include <bof3/story/data/plchar_program.hpp>
#include <bof3/story/adult/scena_adult.hpp>
#include <bof3/story/childhood/scena_childhood.hpp>
#include <bof3/story/data/scenario_program.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/render/ui/title_overlay.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/progression.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <bof3/systems/script/actor_script_vm.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/view_model_snapshot.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <bof3/systems/world/world_map_controller.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/world.hpp>
#include <openbof/contract.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/registry.hpp>
#include <memory>
#include <variant>
#include <vector>

namespace bof3::shell {

using ::core::u8;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::f32;
using ::core::f64;
using ::core::usize;
using ::core::byte;
using ::core::ByteSpan;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::Opt;
using ::core::Vec2;
using ::core::Vec3;
inline constexpr u32 kShellStateSchemaVersion = 2u;
inline constexpr u16 kDaunaMineAreaId = 24u;
inline constexpr u32 kDefaultViewportW = 640u;
inline constexpr u32 kDefaultViewportH = 480u;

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

struct ShellMeshBatch {
    u64 texture_id = 0u;
    u32 layer = 1u;
    u8 blend = openbof::kBlendAlpha;
    bool depth_write = true;
    std::vector<openbof::MeshVertex> vertices{};
    std::vector<u32> indices{};
};

struct ShellRenderScratch {
    ankerl::unordered_dense::map<u64, u64> uploaded_stamps{};
    ui::ChromeDrawBuffer chrome{};
    std::vector<openbof::Quad2D> quads{};
    std::vector<openbof::Triangle2D> tris{};
    std::vector<openbof::Label2D> labels{};
    std::vector<openbof::SpriteDraw> sprites{};
    std::vector<ShellMeshBatch> batches{};
    usize active_batch_count = 0u;
    std::vector<openbof::MeshDraw> meshes{};
    std::vector<u32> slot_remap{};
    std::vector<u16> patched_grid{};
    std::vector<std::array<f32, kQuadCornerCount>> patched_heights{};
    menu::CampRenderBatch camp_batch{};
    overlays::PsxPrimEmitter emitter{};
    std::vector<openbof::MeshVertex> emitter_verts{};
    std::vector<u32> emitter_indices{};
    std::vector<openbof::MeshDraw> emitter_draws{};
    ui::UiDrawBatch ui_batch{};
    usize last_geometry_count = 0u;
    usize last_model_count = 0u;

    void PreReserve();
    void ResetBatches() noexcept;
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

    // GameModuleApi v1.1 dev/modding hooks.
    bool ReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths, usize mod_count);
    [[nodiscard]] bool QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const;
    bool ExecDevCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size);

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
    [[nodiscard]] const overlays::ProgramRegistry<overlays::PlCharProgram>& PlChars() const noexcept {
        return m_plchars;
    }

    [[nodiscard]] SceneKind ActiveSceneKind() const noexcept;
    [[nodiscard]] const char* ActiveModeName() const noexcept;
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
    [[nodiscard]] const GameContent* Content() const noexcept { return m_content; }
    [[nodiscard]] const bof3::core::CatalogView& Catalog() const noexcept { return m_catalog_view; }
    [[nodiscard]] const FieldMap* CurrentArea() const noexcept { return m_current_area; }
    [[nodiscard]] media::SPUSynth* SpuSynth() noexcept { return m_spu_synth.get(); }
    [[nodiscard]] const Str& HeroName() const noexcept { return m_hero_name; }
    [[nodiscard]] const Str& StatusBanner() const noexcept { return m_status_banner; }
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
    void StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                        f64 fixed_dt);
    void StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x,
                       f32 look_y, f64 fixed_dt);

    // Native content, modding, audio, and video wiring (shell_content.cpp).
    void AttachContentFromServices(const openbof::HostServiceTable* services);
    [[nodiscard]] bool AttachCookedContentFromVfs(const openbof::HostServiceTable* services);
    void RefreshCookedVfsServices(const openbof::HostServiceTable* services) noexcept;
    void InitializeModdingAndAudio(const openbof::HostServiceTable* services);
    void PlayAreaMusic(const FieldMap& area, Vec2 pos) noexcept;
    void CloseVideoStream(const openbof::HostServiceTable* services) noexcept;
    void LoadFieldAreaData(FieldScene& field, Opt<Vec3> explicit_spawn);

    // Native render extraction helpers (shell_render.cpp).
    void RenderTitleScene(const openbof::HostServiceTable* services, const TitleScene& title) const;
    void RenderFieldScene(const openbof::HostServiceTable* services, const FieldScene& field) const;
    void RenderBattleScene(const openbof::HostServiceTable* services, const BattleScene& battle) const;
    void RenderCampScene(const openbof::HostServiceTable* services, const CampSceneState& camp) const;
    void RenderWorldMapScene(const openbof::HostServiceTable* services, const WorldMapScene& wm) const;
    void RenderFishingScene(const openbof::HostServiceTable* services, const FishingScene& fishing) const;
    void RenderFairyVillageScene(const openbof::HostServiceTable* services, const FairyVillageScene& village) const;
    void RenderMenuScene(const openbof::HostServiceTable* services, const MenuScene& menu_scene) const;
    void RenderInnScene(const openbof::HostServiceTable* services, const InnScene& inn) const;
    void RenderShopScene(const openbof::HostServiceTable* services, const ShopScene& shop) const;
    [[nodiscard]] ui::WindowSkin ActiveWindowSkin() const noexcept;
    void RenderFieldAreaGeometry(const openbof::HostServiceTable* services, const FieldMap& area, u32 area_index,
                                 const field::FieldCamera& camera, const FieldScene* field_scene,
                                 bool hide_field_actors) const;
    void EmitFrameHud(const openbof::HostServiceTable* services) const;

    sim::SimWorld m_world{};
    sim::EventBus m_bus{};
    sim::DeterministicRng m_battle_rng{0x19970911ULL, sim::RngMode::Original};
    bof3::core::GameRand m_game_rand{0x19970911u, bof3::core::RngPolicy::RetailClassic};
    bof3::core::PlayClock::State m_play_clock{};
    bof3::core::PrecisionPolicy m_precision{bof3::core::QuantizationMode::RetailParity};
    bof3::core::TickCadence m_cadence{bof3::core::TickMode::Gameplay30Hz};
    bof3::core::FlagBank m_flags{};
    bof3::core::AreaCache m_area_cache{};
    bof3::core::CatalogView m_catalog_view{};
    ui::BitmapFontMetrics m_font_metrics{};
    bof3::party::MasterRoster m_masters{};
    bof3::party::DragonCatalog m_dragons{};
    overlays::ProgramRegistry<overlays::ScenarioProgram> m_scenarios{};
    overlays::ProgramRegistry<overlays::AreaProgram> m_areas{};
    overlays::ProgramRegistry<overlays::bmagic::BMagicProgram> m_bmagic{};
    overlays::ProgramRegistry<overlays::boss::BossOverlayProgram> m_bosses{};
    overlays::ProgramRegistry<overlays::PlCharProgram> m_plchars{};

    systems::PartyRoster m_roster{};
    systems::Inventory m_inventory{};
    FieldStory m_story{};
    FieldMap m_fallback_area{};
    Str m_hero_name{"Ryu"};
    Str m_status_banner{};
    u64 m_tick_count = 0u;
    u64 m_save_count = 0u;
    u64 m_reload_count = 0u;
    u32 m_chapter = 0u;
    u32 m_scene_number = 0u;
    u32 m_scene_step = 0u;
    u8 m_window_style = 0u;
    u8 m_window_clut = 0u;
    u32 m_prev_buttons = 0u;
    u32 m_viewport_w = kDefaultViewportW;
    u32 m_viewport_h = kDefaultViewportH;
    u32 m_current_area_index = kDaunaMineAreaId;
    f64 m_play_seconds = 0.0;
    u64 m_video_stream = 0u;
    u64 m_active_music_track = 0u;
    bool m_rules_registered = false;
    bool m_spu_attached = false;

    const openbof::HostServiceTable* m_services = nullptr;
    std::shared_ptr<GameContent> m_cooked_content{};
    const GameContent* m_content = nullptr;
    const FieldMap* m_current_area = nullptr;
    std::unique_ptr<media::SPUSynth> m_spu_synth{};

    mutable field::AreaPresenter m_area_presenter{};
    mutable ui::RetailUiPresenter m_ui_presenter{};
    mutable ShellRenderScratch m_render{};

    SceneVariant m_scene{std::in_place_type<TitleScene>};
};

} // namespace bof3::shell
