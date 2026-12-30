#pragma once

// SceneHost coordinator backed by an open IScene/SceneFactory/SceneStack architecture and focused sub-hosts.
// Render scratch buffers, presenters, story registries, and SPU synth live in separate sub-host headers so
// translation units include only what they actually touch.

#include <bof3/extras/achievements.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/hud_overlays.hpp>
#include <bof3/story/scenarios/scenario.hpp>
#include <bof3/systems/core/area_cache.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/core/tick_cadence.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/sim/runtime.hpp>

#include "dev_room_actions.hpp"
#include "qol_actions.hpp"
#include "scene_stack.hpp"
#include "scene_states.hpp"
#include "scene_types.hpp"

#include <array>
#include <memory>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3::audio {
class SPUSynth;
} // namespace bof3::audio

namespace bof3::party {
class DragonCatalog;
class MasterRoster;
} // namespace bof3::party

namespace bof3::story {
struct AreaProgram;
struct FieldPartyPreset;
} // namespace bof3::story

namespace bof3::ui {
struct UiDrawBatch;
struct WindowSkin;
} // namespace bof3::ui

namespace bof3::scene {

struct SceneRenderSubHost;
struct SceneStoryAudioSubHost;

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

[[nodiscard]] usize ResolvePartySpriteSlot(const CharacterIdentity& id) noexcept;
[[nodiscard]] usize ResolvePartySpriteSlot(const party::PartyRoster& roster, CharacterId id) noexcept;
[[nodiscard]] usize ResolvePartySpriteSlot(const battle::BattleRoster& roster, BattlerId id) noexcept;
[[nodiscard]] usize ResolvePartySpriteSlotFromForm(CharacterForm form) noexcept;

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

    // Complete handover snapshot serialization (<50 ms mid-battle F5 round-trip).
    [[nodiscard]] usize Serialize(std::vector<byte>& out_bytes) const;
    [[nodiscard]] bool Deserialize(ByteSpan bytes);

    // GameModuleApi v1.1 dev/modding hooks.
    bool ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count);
    [[nodiscard]] bool QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const;
    bool ExecDevCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size);

    // Open scene stack & factory API.
    [[nodiscard]] SceneFactory& Factory() noexcept { return m_scene_factory; }
    [[nodiscard]] const SceneFactory& Factory() const noexcept { return m_scene_factory; }
    [[nodiscard]] SceneStack& Stack() noexcept { return m_scene_stack; }
    [[nodiscard]] const SceneStack& Stack() const noexcept { return m_scene_stack; }
    bool PushScene(std::unique_ptr<IScene> scene);
    bool PushScene(StrView scene_id);
    bool PopScene();
    bool ReplaceScene(std::unique_ptr<IScene> scene);
    bool ReplaceScene(StrView scene_id);
    bool ResetSceneStack(std::unique_ptr<IScene> root_scene);
    [[nodiscard]] usize SceneStackDepth() const noexcept { return m_scene_stack.Depth(); }
    [[nodiscard]] StrView ActiveSceneId() const noexcept;

    // Typed built-in scene transitions (push/pop overlays preserve suspended field state).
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

    // Story, catalog, and audio sub-host accessors (out-of-line in host.cpp to avoid transitive includes).
    [[nodiscard]] const story::ProgramRegistry<story::ScenarioProgram>& Scenarios() const noexcept;
    [[nodiscard]] story::ProgramRegistry<story::ScenarioProgram>& Scenarios() noexcept;
    [[nodiscard]] const story::ProgramRegistry<story::AreaProgram>& Areas() const noexcept;
    [[nodiscard]] story::ProgramRegistry<story::AreaProgram>& Areas() noexcept;
    [[nodiscard]] const story::ProgramRegistry<story::spells::SpellProgram>& Spells() const noexcept;
    [[nodiscard]] story::ProgramRegistry<story::spells::SpellProgram>& Spells() noexcept;
    [[nodiscard]] const story::ProgramRegistry<story::boss::BossEncounter>& Bosses() const noexcept;
    [[nodiscard]] story::ProgramRegistry<story::boss::BossEncounter>& Bosses() noexcept;
    [[nodiscard]] const story::ProgramRegistry<story::FieldPartyPreset>& PartyPresets() const noexcept;
    [[nodiscard]] story::ProgramRegistry<story::FieldPartyPreset>& PartyPresets() noexcept;
    [[nodiscard]] const story::ScenarioHost& ScenarioHost() const noexcept;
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
    [[nodiscard]] const sim::DeterministicRng& BattleRng() const noexcept { return m_battle_rng; }
    [[nodiscard]] const bof3::core::GameClock& ClockCadence() const noexcept { return m_game_clock; }
    void SetGameplayClockMode(bof3::core::TickMode mode) noexcept { m_game_clock.SetMode(mode); }
    [[nodiscard]] const ReturnLocation& SavedReturnLocation() const noexcept { return m_return_location; }
    void PlaySfxCue(u16 cue_id) noexcept;
    void PlayTitleMusic() noexcept;
    void PlayBattleMusic(u16 encounter_id = 0u) noexcept;
    void PlayVictoryMusic() noexcept;
    void SetStudioMix(bool enabled, bool ducking) noexcept;
    void SyncAudioMix() noexcept;
    static void ApplyZoneEncounterRate(FieldScene& field, const FieldMap& area, Vec2 pos) noexcept;
    void SyncFieldPartyForms(FieldScene& field) const;
    void CaptureReturnLocation() noexcept;
    [[nodiscard]] const bof3::party::DragonCatalog& Dragons() const noexcept;
    [[nodiscard]] const bof3::party::MasterRoster& Masters() const noexcept;
    [[nodiscard]] const bof3::core::StableIdRegistry& StableIds() const noexcept;
    [[nodiscard]] const sim::PrototypeDb& LivePrototypes() const noexcept;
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
    [[nodiscard]] u32 CurrentAreaIndex() const noexcept { return m_current_area_index; }
    [[nodiscard]] audio::SPUSynth* SpuSynth() noexcept;
    [[nodiscard]] StrView ActiveLocale() const noexcept { return m_active_locale; }
    void SetActiveLocale(StrView locale) { m_active_locale = locale.empty() ? Str{"en"} : Str{locale}; }
    [[nodiscard]] Span<const Str> LoadedModNames() const noexcept { return m_loaded_mod_names; }
    [[nodiscard]] const Str& HeroName() const noexcept { return m_hero_name; }
    [[nodiscard]] const Str& StatusBanner() const noexcept { return m_status_banner; }
    [[nodiscard]] u64 TickCount() const noexcept { return m_tick_count; }
    [[nodiscard]] u64 SaveCount() const noexcept { return m_save_count; }
    [[nodiscard]] u64 ReloadCount() const noexcept { return m_reload_count; }

    void SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept;
    void SetPrecisionMode(bof3::core::QuantizationMode mode) noexcept {
        SetPrecisionPolicy(bof3::core::PrecisionPolicy{mode});
    }
    [[nodiscard]] bool SetPrecisionFromName(StrView name) noexcept;
    [[nodiscard]] bof3::core::PrecisionPolicy Precision() const noexcept { return m_precision; }
    [[nodiscard]] bof3::core::QuantizationMode PrecisionMode() const noexcept { return m_precision.mode; }

    [[nodiscard]] bool CanSaveToMemoryCard() const noexcept;
    [[nodiscard]] save::WorldSnapshot CaptureSnapshot() const;
    bool RestoreSnapshot(const save::WorldSnapshot& snap);
    [[nodiscard]] save::SaveGame BuildSaveGame() const;
    bool ApplySaveGame(const save::SaveGame& game);
    void FlushModSaves() noexcept;
    [[nodiscard]] save::SlotStorage& SaveSlots() noexcept { return m_save_slots; }
    [[nodiscard]] const save::SlotStorage& SaveSlots() const noexcept { return m_save_slots; }
    [[nodiscard]] save::PersistentMinigameState& MinigameState() noexcept { return m_minigame_state; }
    [[nodiscard]] const save::PersistentMinigameState& MinigameState() const noexcept { return m_minigame_state; }
    bool SaveToSlot(u32 slot_1_based, save::MemoryCardPort port = save::MemoryCardPort::Port1);
    bool LoadFromSlot(u32 slot_1_based, save::MemoryCardPort port = save::MemoryCardPort::Port1);
    void RunScenarioInit(u32 scenario_id);
    void ApplyMenuConfig(const menu::CampMenuConfig& cfg, battle::FormationId formation) noexcept;

    [[nodiscard]] battle::FormationId ActiveFormation() const noexcept { return m_battle_formation; }
    [[nodiscard]] const story::ScenarioState& ScenarioState() const noexcept { return m_scenario_state; }
    [[nodiscard]] u32 ActiveScenarioId() const noexcept { return m_active_scenario_id; }
    [[nodiscard]] u32 SceneNumber() const noexcept { return m_scene_number; }
    [[nodiscard]] u32 SceneStep() const noexcept { return m_scene_step; }
    [[nodiscard]] const story::PsxPrimEmitter& RenderEmitter() const noexcept;
    [[nodiscard]] u8 WindowStyle() const noexcept { return m_window_style; }
    [[nodiscard]] u8 MessageSpeed() const noexcept { return m_message_speed; }
    [[nodiscard]] bool MonoSound() const noexcept { return m_mono_sound; }
    [[nodiscard]] const menu::CampCursorMemory& CampCursorMemory() const noexcept { return m_camp_cursor_memory; }
    [[nodiscard]] menu::CampCursorMemory& CampCursorMemory() noexcept { return m_camp_cursor_memory; }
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

    // Built-in IScene dispatch entry points (called by builtin_scenes.cpp).
    void StepTitleScene(TitleScene& title, const SceneTickInput& input);
    void StepFieldScene(FieldScene& field, const SceneTickInput& input);
    void StepBattleScene(BattleScene& battle, const SceneTickInput& input);
    void StepCampScene(CampSceneState& camp, const SceneTickInput& input);
    void StepMenuScene(MenuScene& menu_scene, const SceneTickInput& input);
    void StepInnScene(InnScene& inn, const SceneTickInput& input);
    void StepShopScene(ShopScene& shop, const SceneTickInput& input);
    void StepWorldMapScene(WorldMapScene& wm, const SceneTickInput& input);
    void StepFishingScene(FishingScene& fishing, const SceneTickInput& input);
    void StepFairyVillageScene(FairyVillageScene& village, const SceneTickInput& input);

    void RenderTitleScene(const sdk::HostServiceTable* services, const TitleScene& title) const;
    void RenderFieldScene(const sdk::HostServiceTable* services, const FieldScene& field, f64 alpha = 1.0) const;
    void RenderBattleScene(const sdk::HostServiceTable* services, const BattleScene& battle, f64 alpha = 1.0) const;
    void RenderCampScene(const sdk::HostServiceTable* services, const CampSceneState& camp) const;
    void RenderWorldMapScene(const sdk::HostServiceTable* services, const WorldMapScene& wm) const;
    void RenderFishingScene(const sdk::HostServiceTable* services, const FishingScene& fishing) const;
    void RenderFairyVillageScene(const sdk::HostServiceTable* services, const FairyVillageScene& village) const;
    void RenderMenuScene(const sdk::HostServiceTable* services, const MenuScene& menu_scene) const;
    void RenderInnScene(const sdk::HostServiceTable* services, const InnScene& inn) const;
    void RenderShopScene(const sdk::HostServiceTable* services, const ShopScene& shop) const;

    void PrepareRestoredFieldScene(FieldScene& field, Opt<Vec3> explicit_spawn);
    void RestoreSuspendedFieldArea(const FieldMap* area, u32 area_index) noexcept;
    void OnFieldResumed(FieldScene& field);
    void PopulateBattleSceneState(BattleScene& battle, u16 encounter_id, Span<const Enemy> enemies, bool scripted);
    void SyncScenarioFlagsFromBank();

private:
    void RegisterAllOverlays();
    void EnsureDefaultParty();
    void SyncReplacementUi(u32 mask);
    void SeedInitialUiBindings(const sdk::HostServiceTable* services);
    void HandleUiAction(const sdk::UiActionEvent& action, u32& pressed);
    void RegisterLuauHostExtensions(sim::LuauHost& luau);
    void BootstrapLuauModsFromVfs(const sdk::HostServiceTable* services);
    void EnforceRuntimeRuleLimits();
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
    void SyncScenarioHostFromShell(const FieldScene* field, u32 pressed_mask);
    void ExecuteScenarioActions(FieldScene* field);
    void ApplyStoryPartySetup(u32 preset_id);
    void HydrateDefaultSpuBank();
    void StepTitleSceneTick(TitleScene& title, u32 repeated, u32 pressed);
    void StepFieldDialogue(FieldScene& field, u32 repeated, u32 pressed, f64 fixed_dt);
    void StepFieldScenarioAndArea(FieldScene& field, u32 pressed);
    bool ExecuteSingleScenarioAction(const story::ScenarioAction& act, FieldScene* field);
    void InteractWithChest(FieldScene& field, const Placement& chest);
    void RestoreBaseWorldState(const save::WorldSnapshot& snap);
    void RestoreSnapshotScene(const save::WorldSnapshot& snap);

    // Native content, modding, audio, and video wiring (content.cpp).
    void AttachContentFromServices(const sdk::HostServiceTable* services);
    [[nodiscard]] bool AttachCookedContentFromVfs(const sdk::HostServiceTable* services);
    void RefreshCookedVfsServices(const sdk::HostServiceTable* services) noexcept;
    void BuildRetailBaselineCatalog(sim::PrototypeDb& out_db, bof3::core::StableIdRegistry& out_ids) const;
    void CommitLiveCatalog(sim::PrototypeDb catalog, bof3::core::StableIdRegistry ids);
    void SyncLivePrototypesFromLuau(const sim::PrototypeDb& db);
    void HydrateCatalogSubsystems();
    void InitializeModdingAndAudio(const sdk::HostServiceTable* services);
    void PlayAreaMusic(const FieldMap& area, Vec2 pos) noexcept;
    void CloseVideoStream(const sdk::HostServiceTable* services) noexcept;
    void LoadFieldAreaData(FieldScene& field, Opt<Vec3> explicit_spawn);

    [[nodiscard]] ui::WindowSkin ActiveWindowSkin() const noexcept;
    void RenderFieldAreaGeometry(const sdk::HostServiceTable* services, const FieldMap& area, u32 area_index,
                                 const field::FieldCamera& camera, const FieldScene* field_scene,
                                 bool hide_field_actors, f64 alpha = 1.0) const;
    void EmitFrameHud(const sdk::HostServiceTable* services) const;

    // Reverse destruction order: backing runtime/memory/content outlive sub-hosts and scenes.
    sim::SimRuntime m_runtime{};
    sim::ConnectionGroup m_script_events{};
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
    u16 m_last_sfx_cue = 0u;
    bool m_autorun = false;
    u8 m_controller_preset = 0u;
    u8 m_message_speed = 1u;
    bool m_mono_sound = false;
    bool m_cursor_memory = false;
    menu::CampCursorMemory m_camp_cursor_memory{};
    bool m_vibration = true;
    bof3::core::FlagBank m_flags{};
    bof3::core::AreaCache m_area_cache{};
    bof3::core::CatalogView m_catalog_view{};

    party::PartyRoster m_roster{};
    party::Inventory m_inventory{};
    FieldStory m_story{};
    FieldMap m_fallback_area{};
    Str m_hero_name{"Ryu"};
    Str m_status_banner{};
    Str m_active_locale{"en"};
    Str m_last_pushed_toast{};
    std::vector<Str> m_loaded_mod_names{};
    bool m_ui_settings_overlay_open = false;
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
    bool m_startup_luau_bootstrapped = false;
    bool m_spu_attached = false;
    bool m_spu_bank_loaded = false;
    bool m_ending_credits_active = false;
    u32 m_ending_credits_ticks = 0u;

    save::SlotStorage m_save_slots{};
    save::PersistentMinigameState m_minigame_state{};
    std::array<std::vector<byte>, save::kPs1MemCardPortCount> m_memcards{};
    story::ScenarioState m_scenario_state{};
    battle::FormationId m_battle_formation = battle::FormationId::Normal;
    extras::ScalingRuntimeState m_scaling_state{};
    extras::EnhancedSettings m_enhanced{};
    extras::HudToastState m_toast{};
    ::core::AchievementRegistry m_achievements{};
    std::vector<::core::StrID> m_unlocked_scratch{};
    DevRoomReturnSnapshot m_dev_room_return{};
    bool m_dev_room_studio_mix = false;
    bool m_dev_room_ducking = false;
    u32 m_auto_hidden_ui_screens = 0u;
    FieldMap m_dev_room_map{};
    u8 m_dev_room_level_tier = 0u;
    u8 m_dev_room_scaling_tier = 0u;

    const sdk::HostServiceTable* m_services = nullptr;
    const GameContent* m_content = nullptr;
    const FieldMap* m_current_area = nullptr;

    ::core::memory::HeapBox<SceneStoryAudioSubHost> m_story_audio;
    mutable ::core::memory::HeapBox<SceneRenderSubHost> m_render_subhost;

    SceneFactory m_scene_factory{};
    SceneStack m_scene_stack{};
    SceneVariant m_scene{std::in_place_type<TitleScene>};
};

// Cross-TU battle and field interaction helpers.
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
[[nodiscard]] f32 ComputeWideBossFramingShiftPx(u32 extra_cols, bool eligible) noexcept;

} // namespace bof3::scene
