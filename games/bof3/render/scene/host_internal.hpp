#pragma once

// std::variant scene host (bof3::scene::SceneHost) running 100% natively on Wave 3-7 domain modules
// with zero dependency on legacy bof3::slice or bof3::story, and complete <50 ms WorldSnapshot hot-reload.

#include <bof3/extras/achievements.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/hud_overlays.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <bof3/render/scene/area_presenter.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/title_overlay.hpp>
#include <bof3/render/ui/view_model_snapshot.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <bof3/story/areas/area.hpp>
#include <bof3/story/encounters/battle_flow.hpp>
#include <bof3/story/encounters/bosses.hpp>
#include <bof3/story/encounters/characters.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/story/scenarios/scenario.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>
#include <bof3/systems/core/area_cache.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/tick_cadence.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/field/camp_scene.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/field/dialogue_box.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/menu_overlay_helpers.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/progression.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <bof3/systems/script/actor_script_vm.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>
#include <bof3/systems/world/map_controller.hpp>
#include <engine/sim/runtime.hpp>

#include "dev_room_actions.hpp"
#include "qol_actions.hpp"

#include <ankerl/unordered_dense.h>
#include <limits>
#include <memory>
#include <sdk/contract.hpp>
#include <variant>
#include <vector>

namespace bof3::scene {

using extras::BuildDevRoomFieldMap;
using extras::BuildOverlayFramePlan;
using extras::DevRoomChamber;
using extras::DevRoomEntities;
using extras::DevRoomEntityRole;
using extras::DevRoomEntitySpec;
using extras::DevRoomEntryVerdict;
using extras::DevRoomReturnSnapshot;
using extras::DevRoomVerdictReason;
using extras::FindDevRoomEntity;
using extras::HudVisibilityContext;
using extras::IsDevRoomArea;
using extras::kDevRoomAreaId;
using extras::kDevRoomAreaSlug;
using extras::kDevRoomHubSpawn;
using extras::OverlayFramePlan;
using extras::ScenePhase;

using ::core::byte;
using ::core::ByteSpan;
using ::core::f32;
using ::core::f64;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec3;
inline constexpr u32 kShellStateSchemaVersion = 2u;
inline constexpr u16 kDaunaMineAreaId = 24u;
inline constexpr u32 kDefaultViewportW = 640u;
inline constexpr u32 kDefaultViewportH = 480u;
inline constexpr usize kFieldSpriteStride = 9u;
inline constexpr usize kBattleSpriteBase = 27u;
inline constexpr usize kPartySpriteSlotCount = 7u;
inline constexpr usize kBackFieldSpriteBase = 64u;
inline constexpr u64 kAtlasTexBaseId = 0x100000ULL;
inline constexpr u64 kSpriteTexBaseId = 0x300000ULL;

namespace sfx {
inline constexpr u8 kCursor = 1u;
inline constexpr u8 kConfirm = 2u;
inline constexpr u8 kPortal = 3u;
inline constexpr u8 kRingSwitch = 4u;
inline constexpr u8 kLeaderAction = 4u;
inline constexpr u8 kTitleStart = 5u;
inline constexpr u8 kVictory = 5u;
inline constexpr u8 kChest = 5u;
inline constexpr u8 kCancel = 6u;
inline constexpr u8 kError = 7u;
inline constexpr u8 kHit = 8u;
inline constexpr u8 kSpell = 9u;
} // namespace sfx

[[nodiscard]] usize ResolvePartySpriteSlot(const CharacterIdentity& id) noexcept;
[[nodiscard]] usize ResolvePartySpriteSlot(const party::PartyRoster& roster, CharacterId id) noexcept;
[[nodiscard]] usize ResolvePartySpriteSlot(const battle::BattleRoster& roster, BattlerId id) noexcept;
[[nodiscard]] usize ResolvePartySpriteSlotFromForm(CharacterForm form) noexcept;
[[nodiscard]] const Item* MatchInventoryStackItem(const GameContent* content, ::core::StrID stack_id);

struct TitleScene {
    ui::title::TitleOverlay overlay{};
    ui::title::TitleConfigOptions config{};
};

struct ReturnLocation {
    u16 area_id = kDaunaMineAreaId;
    Str area_slug{"area024"};
    Vec3 position{12.0f, 0.0f, 12.0f};
    u8 facing = 0u;
    bool valid = false;
};

struct ScreenFade {
    bool active = false;
    bool fading_out = false;
    bool fade_only = false;
    f32 alpha = 0.0f;
    u16 target_area = kDaunaMineAreaId;
    Str target_slug{};
    Opt<Vec3> target_pos{};
    bool to_world_map = false;
};

struct InputRepeater {
    static constexpr f64 kInitialDelaySec = 15.0 / 60.0;
    static constexpr f64 kRepeatIntervalSec = 4.0 / 60.0;

    u32 last_held = 0u;
    f64 hold_timer = 0.0;
    bool repeating = false;

    [[nodiscard]] u32 Step(u32 held, u32 pressed, f64 dt) noexcept {
        constexpr u32 kDirMask = sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight;
        const u32 dir_held = held & kDirMask;
        u32 out = pressed;
        if (dir_held == 0u) {
            last_held = 0u;
            hold_timer = 0.0;
            repeating = false;
            return out;
        }
        if (dir_held != last_held) {
            last_held = dir_held;
            hold_timer = 0.0;
            repeating = false;
            return out;
        }
        hold_timer += dt;
        const f64 threshold = repeating ? kRepeatIntervalSec : kInitialDelaySec;
        if (hold_timer >= threshold) {
            hold_timer -= threshold;
            repeating = true;
            out |= dir_held;
        }
        return out;
    }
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

enum class FieldDialogueAction : u8 {
    None = 0,
    SaveStatue,
    InnConfirm,
    StoryChoice,
    DevRoomExitConfirm,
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

enum class BattlePhase : u8 {
    Command = 0,
    Execute = 1,
    Victory = 2,
    Escaped = 3,
    Defeat = 4,
};

struct BattlePopupAnim {
    battle::BattleDamagePopup popup{};
    BattlerId target = kInvalidBattlerId;
    u32 age_ticks = 0u;
    u32 remaining_ticks = 0u;
};

enum class BattleSubmenuKind : u8 {
    None = 0,
    Ability = 1,
    Item = 2,
    DragonGene = 3,
    Formation = 4,
    Equip = 5,
};

struct BattleLevelUpEntry {
    Str name{};
    i64 previous_level = 1;
    i64 new_level = 1;
    i64 hp_gain = 0;
    i64 ap_gain = 0;
    i64 pwr_gain = 0;
    i64 def_gain = 0;
    i64 agl_gain = 0;
    i64 int_gain = 0;
    std::vector<u32> unlocked_skills{};
};

struct BattleScene {
    u16 encounter_id = 0u;
    bool scripted = false;
    u8 escape_attempts = 0u;
    BattlePhase phase = BattlePhase::Command;
    u32 anim_tick = 0u;
    u32 action_ticks = 0u;
    u32 execute_elapsed_ticks = 0u;
    bool execute_effects_triggered = false;
    bool round_initialized = false;
    bool auto_battle = false;
    bool targeting_allies = false;
    usize active_actor_index = 0u;
    BattlerId exec_actor = kInvalidBattlerId;
    BattlerId exec_target = kInvalidBattlerId;
    ActionKind exec_kind = ActionKind::Attack;
    u32 exec_turn_ticks = 0u;
    BattlerId hurt_flash_entity = kInvalidBattlerId;
    u32 hurt_flash_ticks = 0u;
    battle::FormationId formation = battle::FormationId::Normal;
    battle::BattleRoster roster{};
    battle::TurnScheduler scheduler{};
    battle::CommandRing ring{};
    battle::CombatResolver resolver{};
    story::boss::GaryMoguEncounterState gary_mogu{};
    story::boss::BossState boss_ctx{};
    BossEndingDecision ending_decision{};
    story::spells::ChildhoodSpellState active_magic{};
    story::spells::SpellState bmagic_ctx{};
    const story::spells::SpellProgram* active_bmagic_prog = nullptr;
    mutable story::PsxPrimEmitter vfx_emitter{};
    story::battle::VictoryState end_state{};
    std::vector<BattlerId> allies{};
    std::vector<BattlerId> enemies{};
    std::vector<BattlerId> living_enemy_pool{};
    std::vector<Enemy> enemy_defs{};
    std::vector<u8> enemy_death_ticks{};
    std::vector<std::pair<BattlerId, CommandChoice>> committed{};
    std::vector<BattlePopupAnim> popups{};
    std::vector<BattleLevelUpEntry> level_ups{};
    std::vector<i64> round_prev_enemy_hp{};
    std::vector<i64> round_prev_party_hp{};
    std::array<party::GeneId, party::kDragonMaxGenes> selected_genes{
        party::GeneId::Empty,
        party::GeneId::Empty,
        party::GeneId::Empty,
    };
    usize selected_gene_count = 0u;
    bool submenu_open = false;
    bool submenu_is_item = false;
    BattleSubmenuKind submenu_kind = BattleSubmenuKind::None;
    StrView submenu_title{};
    std::vector<Str> submenu_labels{};
    std::vector<StrView> submenu_entries{};
    std::vector<u32> submenu_ids{};
    std::vector<u32> submenu_ap_costs{};
    std::vector<u32> submenu_quantities{};
    std::vector<::core::StrID> submenu_stack_ids{};
    usize submenu_cursor = 0u;
    Str examine_report{};
    u32 examine_ticks = 0u;
    Str banner{};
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

struct BatchKey {
    u64 texture_id = 0u;
    u32 layer = 1u;
    u8 blend = sdk::kBlendAlpha;
    bool depth_write = true;

    [[nodiscard]] bool operator==(const BatchKey&) const noexcept = default;
};

struct BatchKeyHash {
    [[nodiscard]] usize operator()(const BatchKey& k) const noexcept {
        constexpr u64 kMix = 0x9e3779b97f4a7c15ULL;
        u64 h = ankerl::unordered_dense::hash<u64>{}(k.texture_id);
        const u64 packed = (u64{k.layer} << 16u) | (u64{k.blend} << 8u) | (k.depth_write ? 1u : 0u);
        h ^= packed + kMix + (h << 6u) + (h >> 2u);
        return static_cast<usize>(h);
    }
};

struct MeshBatch {
    u64 texture_id = 0u;
    u32 layer = 1u;
    u8 blend = sdk::kBlendAlpha;
    bool depth_write = true;
    std::vector<sdk::MeshVertex> vertices{};
    std::vector<u32> indices{};
};

struct RetainedFieldCache {
    const void* services_host = nullptr;
    const FieldMap* area_ptr = nullptr;
    u32 area_index = std::numeric_limits<u32>::max();
    u64 patch_sig = 0u;
    u64 model_sig = 0u;
    std::vector<u8> is_animated_slot{};
    std::vector<u32> animated_cell_indices{};
    std::vector<u32> animated_geom_indices{};
    std::vector<u16> patched_grid{};
    std::vector<std::array<f32, kQuadCornerCount>> patched_heights{};
    std::vector<u64> mesh_handles{};
    std::vector<sdk::RetainedMeshDraw> draws{};
    usize static_geometry_count = 0u;
    usize static_model_count = 0u;
    bool valid = false;
};

struct RenderScratch {
    ankerl::unordered_dense::map<u64, u64> uploaded_stamps{};
    const void* uploaded_services_host = nullptr;
    const FieldMap* uploaded_area_ptr = nullptr;
    u32 uploaded_area_index = std::numeric_limits<u32>::max();
    const GameContent* uploaded_content_ptr = nullptr;
    usize uploaded_sprites_size = 0u;
    ui::ChromeDrawBuffer chrome{};
    std::vector<sdk::Quad2D> quads{};
    std::vector<sdk::Triangle2D> tris{};
    std::vector<sdk::Label2D> labels{};
    std::vector<sdk::SpriteDraw> sprites{};
    std::vector<MeshBatch> batches{};
    ankerl::unordered_dense::map<BatchKey, usize, BatchKeyHash> batch_lookup{};
    usize last_batch_idx = 0u;
    usize active_batch_count = 0u;
    std::vector<sdk::MeshDraw> meshes{};
    std::vector<u32> slot_remap{};
    std::vector<u16> patched_grid{};
    std::vector<std::array<f32, kQuadCornerCount>> patched_heights{};
    RetainedFieldCache retained{};
    menu::CampRenderBatch camp_batch{};
    story::PsxPrimEmitter emitter{};
    std::vector<sdk::MeshVertex> emitter_verts{};
    std::vector<u32> emitter_indices{};
    std::vector<sdk::MeshDraw> emitter_draws{};
    ui::UiDrawBatch ui_batch{};
    usize last_geometry_count = 0u;
    usize last_model_count = 0u;

    void PreReserve();
    void ResetBatches() noexcept;
    void ClearTextureCache() noexcept;
    void ReleaseRetainedMeshes(const sdk::HostServiceTable* services) noexcept;
};

class SceneHost {
public:
    SceneHost();
    ~SceneHost();
    SceneHost(const SceneHost&) = delete;
    SceneHost& operator=(const SceneHost&) = delete;
    SceneHost(SceneHost&&) = delete;
    SceneHost& operator=(SceneHost&&) = delete;

    bool Load(const sdk::HostServiceTable* services, bool is_reload);
    void Quiesce(const sdk::HostServiceTable* services, bool is_reload) noexcept;
    void Unload(const sdk::HostServiceTable* services, bool is_reload) noexcept;
    void Tick(const sdk::HostServiceTable* services, f64 dt);
    void RenderExtract(const sdk::HostServiceTable* services, f64 alpha) const;

    // Complete WorldSnapshot hot-reload serialization (<50 ms mid-battle F5 round-trip).
    [[nodiscard]] usize Serialize(std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool Deserialize(ByteSpan bytes);

    // GameModuleApi v1.1 dev/modding hooks.
    bool ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count);
    [[nodiscard]] bool QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const;
    bool ExecDevCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size);

    // Explicit typed scene transitions (zero god-struct flags).
    void EnterTitle(const io::Vfs* vfs = nullptr);
    void EnterField(u16 area_id, StrView area_slug, Opt<Vec3> explicit_spawn = {});
    void ReturnToField();
    void BeginFieldWarpFade(u16 target_area, StrView target_slug, Opt<Vec3> target_pos = {}, bool to_world_map = false);
    void EnterBattle(u16 encounter_id, Span<const Enemy> enemies, bool scripted = false);
    void EnterCamp(u16 return_area_id, const FieldMap* camp_map = nullptr,
                   Span<const menu::MasterDollEntry> unlocked_masters = {});
    void EnterMenu(menu::CampMenuTab tab = menu::CampMenuTab::Item, bool in_dungeon = false);
    void EnterInn(const menu::InnOffer& offer);
    void EnterShop(u32 store_index, const GameContent& content, const menu::ShopConfig& cfg = {});
    bool EnterWorldMap(u16 world_area_id, const FieldMap* field_map, const WorldMapContent* content,
                       u16 return_from_area = 0u);
    bool EnterFishing(u32 spot_index, const bof3::core::CatalogView* catalog = nullptr);
    void EnterFairyVillage(field::CommuZone zone = field::CommuZone::VillageHub,
                           const bof3::core::CatalogView* catalog = nullptr);
    [[nodiscard]] bool IsBlockingStoryArea(u16 area_id) const noexcept;
    [[nodiscard]] DevRoomEntryVerdict CanEnterDevRoom() const noexcept;
    [[nodiscard]] DevRoomEntryVerdict TryEnterDevRoom();
    void ExitDevRoom();
    [[nodiscard]] bool HandleDevRoomInteract(FieldScene& field, const Placement& target);
    [[nodiscard]] const DevRoomReturnSnapshot& DevRoomReturn() const noexcept { return m_dev_room_return; }

    [[nodiscard]] const story::ProgramRegistry<story::ScenarioProgram>& Scenarios() const noexcept {
        return m_scenarios;
    }
    [[nodiscard]] story::ProgramRegistry<story::ScenarioProgram>& Scenarios() noexcept { return m_scenarios; }
    [[nodiscard]] const story::ProgramRegistry<story::AreaProgram>& Areas() const noexcept { return m_areas; }
    [[nodiscard]] story::ProgramRegistry<story::AreaProgram>& Areas() noexcept { return m_areas; }
    [[nodiscard]] const story::ProgramRegistry<story::spells::SpellProgram>& Spells() const noexcept {
        return m_bmagic;
    }
    [[nodiscard]] story::ProgramRegistry<story::spells::SpellProgram>& Spells() noexcept { return m_bmagic; }
    [[nodiscard]] const story::ProgramRegistry<story::boss::BossEncounter>& Bosses() const noexcept { return m_bosses; }
    [[nodiscard]] story::ProgramRegistry<story::boss::BossEncounter>& Bosses() noexcept { return m_bosses; }
    [[nodiscard]] const story::ProgramRegistry<story::FieldPartyPreset>& PartyPresets() const noexcept {
        return m_plchars;
    }
    [[nodiscard]] story::ProgramRegistry<story::FieldPartyPreset>& PartyPresets() noexcept { return m_plchars; }
    [[nodiscard]] u32 ActivePartyPresetId() const noexcept;
    [[nodiscard]] u8 DispatchAreaScript(u8 script_index);
    [[nodiscard]] story::ScenarioState& ScenarioState() noexcept { return m_scenario_state; }

    [[nodiscard]] SceneKind ActiveSceneKind() const noexcept;
    [[nodiscard]] const char* ActiveModeName() const noexcept;
    [[nodiscard]] SceneVariant& ActiveScene() noexcept { return m_scene; }
    [[nodiscard]] const SceneVariant& ActiveScene() const noexcept { return m_scene; }
    [[nodiscard]] ScenePhase CurrentScenePhase() const noexcept;
    [[nodiscard]] OverlayFramePlan BuildCurrentOverlayPlan(bool dev_overlay_enabled = false) const noexcept;

    [[nodiscard]] sim::SimRuntime& Runtime() noexcept { return m_runtime; }
    [[nodiscard]] const sim::SimRuntime& Runtime() const noexcept { return m_runtime; }
    [[nodiscard]] sim::EventBus& Bus() noexcept { return m_runtime.EventsBus(); }
    [[nodiscard]] const sim::EventBus& Bus() const noexcept { return m_runtime.EventsBus(); }
    [[nodiscard]] sim::DeterministicRng& BattleRng() noexcept { return m_battle_rng; }
    [[nodiscard]] const bof3::core::GameClock& ClockCadence() const noexcept { return m_game_clock; }
    [[nodiscard]] const ReturnLocation& SavedReturnLocation() const noexcept { return m_return_location; }
    void PlaySfxCue(u8 cue_id) noexcept;
    void PlayTitleMusic() noexcept;
    void PlayBattleMusic(u16 encounter_id = 0u) noexcept;
    void PlayVictoryMusic() noexcept;
    void SyncAudioMix() noexcept;
    static void ApplyZoneEncounterRate(FieldScene& field, const FieldMap& area, Vec2 pos) noexcept;
    void SyncFieldPartyForms(FieldScene& field) const;
    void CaptureReturnLocation() noexcept;
    [[nodiscard]] const bof3::party::DragonCatalog& Dragons() const noexcept { return m_dragons; }
    [[nodiscard]] const bof3::party::MasterRoster& Masters() const noexcept { return m_masters; }
    [[nodiscard]] bool EndingCreditsActive() const noexcept { return m_ending_credits_active; }
    [[nodiscard]] u32 EndingCreditsTicks() const noexcept { return m_ending_credits_ticks; }
    [[nodiscard]] party::PartyRoster& Roster() noexcept { return m_roster; }
    [[nodiscard]] const party::PartyRoster& Roster() const noexcept { return m_roster; }
    [[nodiscard]] party::Inventory& Inventory() noexcept { return m_inventory; }
    [[nodiscard]] const party::Inventory& Inventory() const noexcept { return m_inventory; }
    [[nodiscard]] bof3::core::FlagBank& Flags() noexcept { return m_flags; }
    [[nodiscard]] const bof3::core::FlagBank& Flags() const noexcept { return m_flags; }
    [[nodiscard]] bof3::core::GameRand& Rng() noexcept { return m_game_rand; }
    [[nodiscard]] const bof3::core::GameRand& Rng() const noexcept { return m_game_rand; }
    [[nodiscard]] bof3::core::PlayClock::State& Clock() noexcept { return m_play_clock; }
    [[nodiscard]] const bof3::core::PlayClock::State& Clock() const noexcept { return m_play_clock; }
    [[nodiscard]] const GameContent* Content() const noexcept { return m_content; }
    [[nodiscard]] const bof3::core::CatalogView& Catalog() const noexcept { return m_catalog_view; }
    [[nodiscard]] const FieldMap* CurrentArea() const noexcept { return m_current_area; }
    [[nodiscard]] audio::SPUSynth* SpuSynth() noexcept { return &m_spu_synth; }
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
    [[nodiscard]] save::SaveGame BuildSaveGame() const;
    bool ApplySaveGame(const save::SaveGame& game);
    bool SaveToSlot(u32 slot_1_based, save::MemoryCardPort port = save::MemoryCardPort::Port1);
    bool LoadFromSlot(u32 slot_1_based, save::MemoryCardPort port = save::MemoryCardPort::Port1);
    void RunScenarioInit(u32 scenario_id);
    void ApplyMenuConfig(const menu::CampMenuConfig& cfg, battle::FormationId formation) noexcept;

    [[nodiscard]] battle::FormationId ActiveFormation() const noexcept { return m_battle_formation; }
    [[nodiscard]] const story::ScenarioState& ScenarioState() const noexcept { return m_scenario_state; }
    [[nodiscard]] u32 ActiveScenarioId() const noexcept { return m_active_scenario_id; }
    [[nodiscard]] u32 SceneNumber() const noexcept { return m_scene_number; }
    [[nodiscard]] u32 SceneStep() const noexcept { return m_scene_step; }
    [[nodiscard]] const story::PsxPrimEmitter& RenderEmitter() const noexcept { return m_render.emitter; }
    [[nodiscard]] u8 WindowStyle() const noexcept { return m_window_style; }
    [[nodiscard]] u8 MessageSpeed() const noexcept { return m_message_speed; }
    [[nodiscard]] bool MonoSound() const noexcept { return m_mono_sound; }
    [[nodiscard]] u32 SfxCueCount() const noexcept { return m_sfx_cue_count; }
    [[nodiscard]] const ScreenFade& FadeState() const noexcept { return m_fade; }
    [[nodiscard]] extras::ScalingRuntimeState& ScalingState() noexcept { return m_scaling_state; }
    [[nodiscard]] const extras::ScalingRuntimeState& ScalingState() const noexcept { return m_scaling_state; }
    [[nodiscard]] extras::EnhancedSettings& EnhancedSettings() noexcept { return m_enhanced; }
    [[nodiscard]] const extras::EnhancedSettings& EnhancedSettings() const noexcept { return m_enhanced; }
    [[nodiscard]] ::core::AchievementRegistry& Achievements() noexcept { return m_achievements; }
    [[nodiscard]] const ::core::AchievementRegistry& Achievements() const noexcept { return m_achievements; }
    [[nodiscard]] const extras::HudToastState& Toast() const noexcept { return m_toast; }
    void ShowToast(StrView msg, u32 ticks = extras::kDefaultToastTicks) noexcept { m_toast.Show(msg, ticks); }
    bool QuickSave();
    bool QuickLoad();
    bool SwapPartyMember(usize active_idx, usize reserve_idx);
    void SetPartyLimit(u32 limit);
    void ApplyEnhancedVanillaCaps(bool vanilla) noexcept;
    void AppendScenePhaseHudOverlays(ui::UiDrawBatch& batch) const;

private:
    void RegisterAllOverlays();
    void EnsureDefaultParty();
    void StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                        f64 fixed_dt);
    void StepFieldTick(FieldScene& field, u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x,
                       f32 look_y, f64 fixed_dt);
    void StepBattleTick(BattleScene& battle, u32 pressed, u32 repeated, f64 fixed_dt);
    void StepFadeTick(f64 fixed_dt);
    void StepNpcPatrols(FieldScene& field, const FieldMap& area, f64 fixed_dt);
    void StepFieldActorScripts(FieldScene& field, const FieldMap& area);
    [[nodiscard]] bool TryFieldInteract(FieldScene& field, const FieldMap& area);
    void CheckFieldPortalsAndMusic(FieldScene& field, const FieldMap& area);
    void SyncScenarioHostFromShell(const FieldScene* field, u32 pressed_mask) noexcept;
    void ExecuteScenarioActions(FieldScene* field);
    void ApplyStoryPartySetup(u32 preset_id);
    void HydrateDefaultSpuBank();
    void StepTitleSceneTick(TitleScene& title, u32 repeated, u32 pressed);
    void StepFieldDialogue(FieldScene& field, u32 repeated, u32 pressed, f64 fixed_dt);
    void StepFieldScenarioAndArea(FieldScene& field, u32 pressed);
    bool ExecuteSingleScenarioAction(const story::ScenarioAction& act, FieldScene* field);
    void InteractWithChest(FieldScene& field, const Placement& chest);
    void RestoreSnapshotScene(const save::WorldSnapshot& snap);

    // Native content, modding, audio, and video wiring (shell_content.cpp).
    void AttachContentFromServices(const sdk::HostServiceTable* services);
    [[nodiscard]] bool AttachCookedContentFromVfs(const sdk::HostServiceTable* services);
    void RefreshCookedVfsServices(const sdk::HostServiceTable* services) noexcept;
    void InitializeModdingAndAudio(const sdk::HostServiceTable* services);
    void PlayAreaMusic(const FieldMap& area, Vec2 pos) noexcept;
    void CloseVideoStream(const sdk::HostServiceTable* services) noexcept;
    void LoadFieldAreaData(FieldScene& field, Opt<Vec3> explicit_spawn);

    // Native render extraction helpers (shell_render.cpp).
    void RenderTitleScene(const sdk::HostServiceTable* services, const TitleScene& title) const;
    void RenderFieldScene(const sdk::HostServiceTable* services, const FieldScene& field) const;
    void RenderBattleScene(const sdk::HostServiceTable* services, const BattleScene& battle) const;
    void RenderCampScene(const sdk::HostServiceTable* services, const CampSceneState& camp) const;
    void RenderWorldMapScene(const sdk::HostServiceTable* services, const WorldMapScene& wm) const;
    void RenderFishingScene(const sdk::HostServiceTable* services, const FishingScene& fishing) const;
    void RenderFairyVillageScene(const sdk::HostServiceTable* services, const FairyVillageScene& village) const;
    void RenderMenuScene(const sdk::HostServiceTable* services, const MenuScene& menu_scene) const;
    void RenderInnScene(const sdk::HostServiceTable* services, const InnScene& inn) const;
    void RenderShopScene(const sdk::HostServiceTable* services, const ShopScene& shop) const;
    [[nodiscard]] ui::WindowSkin ActiveWindowSkin() const noexcept;
    void RenderFieldAreaGeometry(const sdk::HostServiceTable* services, const FieldMap& area, u32 area_index,
                                 const field::FieldCamera& camera, const FieldScene* field_scene,
                                 bool hide_field_actors) const;
    void EmitFrameHud(const sdk::HostServiceTable* services) const;

    // Reverse destruction order (#138.4): backing runtime/memory/content outlive caches, UI, audio, and scenes.
    sim::SimRuntime m_runtime{};
    std::shared_ptr<GameContent> m_cooked_content{};
    sim::DeterministicRng m_battle_rng{0x19970911ULL, sim::RngMode::Original};
    bof3::core::GameRand m_game_rand{0x19970911u, bof3::core::RngPolicy::RetailClassic};
    bof3::core::PlayClock::State m_play_clock{};
    bof3::core::PrecisionPolicy m_precision{bof3::core::QuantizationMode::RetailParity};
    bof3::core::GameClock m_game_clock{bof3::core::TickMode::Gameplay30Hz};
    InputRepeater m_repeater{};
    ReturnLocation m_return_location{};
    ScreenFade m_fade{};
    u32 m_latched_pressed = 0u;
    u32 m_latched_repeated = 0u;
    u32 m_sfx_cue_count = 0u;
    u8 m_last_sfx_cue = 0u;
    bool m_autorun = false;
    u8 m_controller_preset = 0u;
    u8 m_message_speed = 1u;
    bool m_mono_sound = false;
    bool m_cursor_memory = false;
    bool m_vibration = true;
    bof3::core::FlagBank m_flags{};
    bof3::core::AreaCache m_area_cache{};
    bof3::core::CatalogView m_catalog_view{};
    ui::BitmapFontMetrics m_font_metrics{};
    bof3::party::MasterRoster m_masters{};
    bof3::party::DragonCatalog m_dragons{};
    story::ProgramRegistry<story::ScenarioProgram> m_scenarios{};
    story::ProgramRegistry<story::AreaProgram> m_areas{};
    story::ProgramRegistry<story::spells::SpellProgram> m_bmagic{};
    story::ProgramRegistry<story::boss::BossEncounter> m_bosses{};
    story::ProgramRegistry<story::FieldPartyPreset> m_plchars{};

    party::PartyRoster m_roster{};
    party::Inventory m_inventory{};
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
    u32 m_active_scenario_id = story::Id(story::Chapter::DaunaMine);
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
    bool m_spu_bank_loaded = false;
    bool m_ending_credits_active = false;
    u32 m_ending_credits_ticks = 0u;

    std::array<Opt<save::SaveGame>, save::kPs1MemCardSlotCount> m_save_slots{};
    std::array<std::vector<byte>, save::kPs1MemCardPortCount> m_memcards{};
    story::ScenarioState m_scenario_state{};
    story::ScenarioHost m_scenario_host{};
    script::ActorScriptHost m_actor_script_host{};
    battle::FormationId m_battle_formation = battle::FormationId::Normal;
    extras::ScalingRuntimeState m_scaling_state{};
    extras::EnhancedSettings m_enhanced{};
    extras::HudToastState m_toast{};
    ::core::AchievementRegistry m_achievements{};
    std::vector<::core::StrID> m_unlocked_scratch{};
    DevRoomReturnSnapshot m_dev_room_return{};
    FieldMap m_dev_room_map{};
    u8 m_dev_room_level_tier = 0u;
    u8 m_dev_room_scaling_tier = 0u;

    const sdk::HostServiceTable* m_services = nullptr;
    const GameContent* m_content = nullptr;
    const FieldMap* m_current_area = nullptr;
    audio::SPUSynth m_spu_synth{};

    mutable field::AreaPresenter m_area_presenter{};
    mutable ui::RetailUiPresenter m_ui_presenter{};
    mutable RenderScratch m_render{};

    SceneVariant m_scene{std::in_place_type<TitleScene>};
};

// Cross-TU internal helpers shared across games/bof3/render/scene/ translation units.
void UploadRawCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache, u64 tex_id,
                     u32 w, u32 h, ByteSpan bytes, u64 explicit_stamp = 0u);
void UploadEnemyImageCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                            u64 tex_id, const RenderImage& img);
void Submit2DAndSprites(const sdk::HostServiceTable* services, RenderScratch& scratch, const ScreenFade& fade);
void SubmitUiBatchWithFade(const sdk::HostServiceTable* services, ui::UiDrawBatch& batch, const ScreenFade& fade,
                           RenderScratch& scratch);
void FlushEmitterAndSubmitMeshes(const sdk::HostServiceTable* services, story::PsxPrimEmitter& emitter,
                                 RenderScratch& scratch);
void ClearWorldDrawState(const sdk::HostServiceTable* services);
void ApplyCameraAndEnvironment(const sdk::HostServiceTable* services, Vec3 target, sdk::ColorRGBA clear_color) noexcept;
void MergeUiBatch(const ui::UiDrawBatch& batch, RenderScratch& scratch);
void RenderBattleOverlayWindows(const BattleScene& battle, const GameContent* content,
                                const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin,
                                u32 viewport_w, u32 viewport_h);

[[nodiscard]] Str MemberDisplayName(const CharacterIdentity& id);
[[nodiscard]] Str MemberDisplayName(const party::PartyRoster& roster, CharacterId member);
[[nodiscard]] Str MemberDisplayName(const battle::BattleRoster& roster, BattlerId member);
void RefreshEnemyTargetPool(BattleScene& battle);
void PopulateSubmenu(const SceneHost& host, BattleScene& battle, bool items);
void PopulateFormationSubmenu(const SceneHost& host, BattleScene& battle);
void PopulateEquipSubmenu(const SceneHost& host, BattleScene& battle);
void StepBattleSubmenu(SceneHost& host, BattleScene& battle, u32 repeated, u32 pressed);

void EmitMenuNavigationSfx(SceneHost& host, u32 repeated, u32 pressed) noexcept;
[[nodiscard]] const Placement* ResolvePlacement(const FieldMap& area, const NpcRuntimeState& st) noexcept;
void OpenSimpleDialogue(FieldScene& field, const Str& hero_name, StrView text);
void ApplyPersonalActionHits(SceneHost& host, FieldScene& field, const FieldMap& area,
                             Span<const field::PersonalActionHitResult> hits);

} // namespace bof3::scene
