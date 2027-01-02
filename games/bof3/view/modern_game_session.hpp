#pragma once

// Complete 4-Plane ModernGameSession composing:
//   Plane 1: bof3::data::PrototypeCatalog + core::i18n::LocalizationCatalog + SpriteExtensionRegistry
//   Plane 2: bof3::sim_rules, sim_party, sim_world, sim_battle, sim_minigames, sim_field
//   Plane 3: EnhancementPolicy + sim::LuauHost + sim::SimRuntime
//   Plane 4: bof3::view (SceneProjector, ShadowProjector, AudioUiProjector)
// Features full 11-phase deterministic fixed-tick Step(), read-only interpolated Render(alpha),
// sim::RenderFrameOutput projection, .mcr save/load projection, zero-pointer 'OBM3' POD state
// serialization for live C++ DSO hot-reload, and lockstep oracle attestation hooks.

#include <bof3/sim/battle/battle_machine.hpp>
#include <bof3/sim/field/field_engine.hpp>
#include <bof3/sim/party/save_projection.hpp>
#include <bof3/view/audio_ui_projector.hpp>
#include <bof3/view/shadow_projector.hpp>
#include <engine/core/sha256.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace bof3::view {

inline constexpr f32 kInitialTimeOfDay = 0.35f;
inline constexpr u32 kModernStateMagic = 0x4F424D33u; // "OBM3"
inline constexpr u32 kModernStateVersion = 2u;
inline constexpr u32 kModernStateFlagVanilla = 1u << 0u;

// Scene_ModeStart and the first Scene_EnterMineWhelp entrance.
struct MineEntrance {
    static constexpr u32 kWhelp = 10u;
    static constexpr u16 kArea = 24u;
    static constexpr i8 kStep = 5;
    static constexpr i32 kX = 99;
    static constexpr i32 kY = 12;
    static constexpr u16 kFadeTicks = 2u * 16u;

    [[nodiscard]] static Opt<sim_field::FieldCamera> Camera(const sim_field::FieldMapGrid& map,
                                                            const SceneProjector& scene);
};

struct SessionInput {
    bool move_active = false;
    u8 move_facing = static_cast<u8>(sim_field::Facing::Down);
    bool dash = false;
    bool confirm = false;
    bool cancel = false;
    sim_minigames::FishingInput fishing{};

    // Extended interactive inputs across all 11 phases (default-initialized for backward compatibility).
    i8 menu_delta = 0;
    bool open_menu = false;
    bool open_world_map = false;
    bool jump = false;
    bool switch_leader = false;
    bool field_skill = false;
    bool viewing = false;
    i8 orbit_x = 0;
    i8 orbit_y = 0;
    bool interact = false;
    bool battle_defend = false;
    bool battle_escape = false;
    i32 battle_target_slot = -1;
    u32 battle_ability_id = 0u;
    u32 battle_item_id{};
    i8 option_delta{}, target_delta{};
    i32 shop_quantity = 0;
    bool toggle_sale = false;
    bool shop_sell_mode = false;
    u32 fairy_room_index = 0u;
    u8 fairy_job_type = 0u;
    bool skip_or_fast_forward = false;
};

struct TitlePhaseState {
    u32 menu_cursor = 0u;
    u32 elapsed_ticks = 0u;
    bool new_game_started = false;

    [[nodiscard]] bool operator==(const TitlePhaseState&) const noexcept = default;
};

struct CampPhaseState {
    u32 item{};
    u32 member{};
    u32 menu_cursor = 0u;
    u32 rest_count = 0u;
    u32 elapsed_ticks = 0u;

    [[nodiscard]] bool operator==(const CampPhaseState&) const noexcept = default;
};

struct ShopPhaseState {
    void SelectQuantity(const SessionInput& input);
    u32 selected_stock_index = 0u;
    bool sell_mode = false;
    i64 quantity = 1;
    u32 transactions_completed = 0u;
    i64 last_zenny_delta = 0;
    u32 elapsed_ticks = 0u;

    [[nodiscard]] bool operator==(const ShopPhaseState&) const noexcept = default;
};

struct BattlePhaseState {
    u32 command_cursor = 0u;
    u32 option{};
    i32 target = -1;
    std::vector<sim_battle::BattleAction> orders{};
    u32 rounds_stepped = 0u;
    u32 elapsed_ticks = 0u;
    u32 pending_finish_ticks = 0u;

    [[nodiscard]] bool operator==(const BattlePhaseState&) const noexcept = default;
};

struct WorldMapPhaseState {
    u32 steps_taken = 0u;
    u32 elapsed_ticks = 0u;
    u8 field_counter = 0u;
    bool last_encounter_triggered = false;
    bool last_boat_arrived = false;

    [[nodiscard]] bool operator==(const WorldMapPhaseState&) const noexcept = default;
};

struct FairyVillagePhaseState {
    u32 selected_fairy_slot = 0u;
    u32 selected_room_index = 0u;
    u32 elapsed_ticks = 0u;
    u32 village_ticks_run = 0u;

    [[nodiscard]] bool operator==(const FairyVillagePhaseState&) const noexcept = default;
};

struct CutscenePhaseState {
    u32 elapsed_ticks = 0u;
    u32 steps_executed = 0u;
    bool completed = false;

    [[nodiscard]] bool operator==(const CutscenePhaseState&) const noexcept = default;
};

struct EndingPhaseState {
    u32 credits_tick = 0u;
    u32 total_credits_ticks = 300u;
    f32 scroll_progress = 0.0f;
    bool credits_complete = false;

    [[nodiscard]] bool operator==(const EndingPhaseState&) const noexcept = default;
};

struct SessionTickDigest {
    u64 tick = 0u;
    sim_world::GamePhase phase = sim_world::GamePhase::Title;
    ::core::SHA256Digest sha256{};
    Str hex{};

    [[nodiscard]] bool operator==(const SessionTickDigest&) const noexcept = default;
};

struct SessionTickAttestation {
    u64 tick = 0u;
    sim_world::GamePhase phase = sim_world::GamePhase::Title;
    SessionTickDigest digest{};
    usize field_audio_cue_count = 0u;
    usize fishing_audio_cue_count = 0u;
};

struct ModernRenderFrame {
    void ClearForReuse() noexcept {
        scene.ClearForReuse();
        shadows.ClearForReuse();
        audio.ClearForReuse();
        ui.ClearForReuse();
    }

    ProjectedSceneFrame scene{};
    ProjectedShadowFrame shadows{};
    AudioProjectionResult audio{};
    UiViewSnapshot ui{};
};

class ModernGameSession;
using OracleAttestationHook = std::function<void(const SessionTickAttestation&, const ModernGameSession&)>;

class ModernGameSession {
public:
    explicit ModernGameSession(EnhancementPolicy policy = kEnhancedPolicy, u32 rng_seed = 0xB0F30001u);

    // --- Plane 3 policy & mod control ---
    void SetPolicy(EnhancementPolicy policy);
    [[nodiscard]] const EnhancementPolicy& Policy() const noexcept { return m_policy; }
    [[nodiscard]] bool IsVanilla() const noexcept { return m_policy.IsVanilla(); }

    // --- Plane 1 data & localization ---
    void LoadCatalog(data::PrototypeCatalog catalog);
    [[nodiscard]] ::core::Expected<void, Str> LoadCatalogWithMods(data::PrototypeCatalog catalog,
                                                                  const sdk::HostServiceTable* services);
    [[nodiscard]] ::core::Expected<void, Str> ReloadMods(const sdk::HostServiceTable* services,
                                                         ::core::Span<const sdk::StrView> requested);
    [[nodiscard]] const data::PrototypeCatalog& Catalog() const noexcept { return m_catalog; }
    [[nodiscard]] ::core::i18n::LocalizationCatalog& I18nCatalog() noexcept { return m_i18n_catalog; }
    [[nodiscard]] const ::core::i18n::LocalizationCatalog& I18nCatalog() const noexcept { return m_i18n_catalog; }
    [[nodiscard]] modding::SpriteExtensionRegistry& SpriteExtensions() noexcept { return m_sprite_extensions; }
    [[nodiscard]] const modding::SpriteExtensionRegistry& SpriteExtensions() const noexcept {
        return m_sprite_extensions;
    }

    // --- Plane 2 headless simulation accessors ---
    [[nodiscard]] sim::SimRuntime& Runtime() noexcept { return m_runtime; }
    [[nodiscard]] sim::LuauHost& Luau() noexcept { return m_luau; }
    [[nodiscard]] const sim::LuauHost& Luau() const noexcept { return m_luau; }
    [[nodiscard]] sim_rules::RuleEngine& Rules() noexcept { return m_rules; }
    [[nodiscard]] const sim_rules::RuleEngine& Rules() const noexcept { return m_rules; }
    [[nodiscard]] sim_party::PartySimulationState& Party() noexcept { return m_party; }
    [[nodiscard]] const sim_party::PartySimulationState& Party() const noexcept { return m_party; }
    [[nodiscard]] sim_world::PhaseStack& Phases() noexcept { return m_phases; }
    [[nodiscard]] const sim_world::PhaseStack& Phases() const noexcept { return m_phases; }
    [[nodiscard]] sim_world::WorldNavigator& World() noexcept { return m_world; }
    [[nodiscard]] const sim_world::WorldNavigator& World() const noexcept { return m_world; }
    [[nodiscard]] sim_world::DialogueStepper& Dialogue() noexcept { return m_dialogue; }
    [[nodiscard]] const sim_world::DialogueStepper& Dialogue() const noexcept { return m_dialogue; }
    [[nodiscard]] sim_battle::BattleMachine& Battle() noexcept { return m_battle; }
    [[nodiscard]] const sim_battle::BattleMachine& Battle() const noexcept { return m_battle; }
    [[nodiscard]] sim_minigames::FishingSim& Fishing() noexcept { return m_fishing; }
    [[nodiscard]] const sim_minigames::FishingSim& Fishing() const noexcept { return m_fishing; }
    [[nodiscard]] sim_minigames::FairyVillageSim& FairyVillage() noexcept { return m_fairy_village; }
    [[nodiscard]] const sim_minigames::FairyVillageSim& FairyVillage() const noexcept { return m_fairy_village; }
    [[nodiscard]] sim_field::FieldEngine& Field() noexcept { return m_field; }
    [[nodiscard]] const sim_field::FieldEngine& Field() const noexcept { return m_field; }
    [[nodiscard]] sim_rules::DeterministicRng& Rng() noexcept { return m_rng; }
    [[nodiscard]] const sim_rules::DeterministicRng& Rng() const noexcept { return m_rng; }

    // --- Per-phase state accessors ---
    [[nodiscard]] const TitlePhaseState& TitleState() const noexcept { return m_title_state; }
    [[nodiscard]] const CampPhaseState& CampState() const noexcept { return m_camp_state; }
    [[nodiscard]] const ShopPhaseState& ShopState() const noexcept { return m_shop_state; }
    [[nodiscard]] const BattlePhaseState& BattlePhaseStatus() const noexcept { return m_battle_state; }
    [[nodiscard]] const WorldMapPhaseState& WorldMapState() const noexcept { return m_world_map_state; }
    [[nodiscard]] const FairyVillagePhaseState& FairyVillagePhaseStatus() const noexcept {
        return m_fairy_village_state;
    }
    [[nodiscard]] const CutscenePhaseState& CutsceneState() const noexcept { return m_cutscene_state; }
    [[nodiscard]] const EndingPhaseState& EndingState() const noexcept { return m_ending_state; }

    // --- Plane 4 projector & prop configuration ---
    void StartFieldRoutes();
    void BindTravel(const CachedEmiAreaAsset& area);
    [[nodiscard]] Opt<sim_field::TransitionRequest> TakeTransition() { return std::exchange(m_transition, {}); }
    [[nodiscard]] SceneProjector& SceneView() noexcept { return m_scene_projector; }
    [[nodiscard]] ShadowProjector& ShadowView() noexcept { return m_shadow_projector; }
    [[nodiscard]] AudioUiProjector& AudioUiView() noexcept { return m_audio_ui_projector; }
    void SetChrysmProps(std::vector<ChrysmCrystalProp> props) { m_chrysm_props = std::move(props); }
    void SetDragonGeneProps(std::vector<DragonGeneProp> props) { m_dragon_gene_props = std::move(props); }
    void SetActiveShopId(u32 shop_id) noexcept { m_active_shop_id = shop_id; }
    void SetInterior(bool interior) noexcept { m_interior = interior; }
    void SetTimeOfDay(f32 time_of_day) noexcept { m_time_of_day = time_of_day; }
    void NotifyCameraCut() noexcept;

    // --- High-level deterministic gameplay transitions ---
    [[nodiscard]] bool TransitionPhase(const sim_world::PhaseTransitionRequest& req);
    [[nodiscard]] sim_party::ActionDelta ExecutePartyAction(sim_party::ActionPayload payload);
    [[nodiscard]] sim_field::FieldDelta ExecuteFieldAction(sim_field::FieldActionPayload payload);
    void EmitFieldAudioCue(sim_field::AudioCue cue) { m_pending_field_audio.push_back(cue); }

    // --- Deterministic fixed-tick simulation & Fiedler accumulator (all 11 phases) ---
    void Step(const SessionInput& input = {});
    [[nodiscard]] f64 AdvanceTime(f64 frame_dt_sec, const SessionInput& input = {});

    // --- Pure read-only Plane 4 interpolated rendering (cannot mutate sim state) ---
    void RenderVisualsInto(f64 alpha, u32 viewport_width, u32 viewport_height, ModernRenderFrame& frame,
                           PreviewCamera preview_camera = {}) const;
    void ProjectAudioInto(AudioProjectionResult& out) const;
    [[nodiscard]] ModernRenderFrame Render(f64 alpha, u32 viewport_width = 1280u, u32 viewport_height = 720u) const;
    [[nodiscard]] sim::RenderFrameOutput BuildRenderFrameOutput(f64 alpha, u32 viewport_width = 1280u,
                                                                u32 viewport_height = 720u) const;
    [[nodiscard]] bool SubmitVisuals(const sdk::HostServiceTable& services,
                                     const ModernRenderFrame& frame) const noexcept;
    [[nodiscard]] bool SubmitFrame(const sdk::HostServiceTable& services,
                                   const ModernRenderFrame& frame) const noexcept;

    // --- Save / Load .mcr image round-trip ---
    [[nodiscard]] bool SaveProfile(const sdk::HostServiceTable& host, u32 slot) const;
    void RestoreParty(sim_party::PartySimulationState party);
    void ExportSaveImage(sim_party::SaveBlockImage& out) const;
    [[nodiscard]] ::core::Expected<void, Str> ImportSaveImage(const sim_party::SaveBlockImage& image);

    // --- Zero-pointer POD binary serialization for live C++ DSO hot-reload ('OBM3' + SHA-256) ---
    [[nodiscard]] bool SerializeModernState(std::vector<::core::byte>& out_bytes) const;
    [[nodiscard]] bool DeserializeModernState(::core::Span<const ::core::byte> bytes);
    // The area check runs after full decoding and can veto the restore before any live state changes.
    [[nodiscard]] bool DeserializeModernStateIf(::core::Span<const ::core::byte> bytes,
                                                const std::function<bool(u16)>& prepare_area);

    // --- Lockstep oracle attestation ---
    void SetOracleAttestationHook(OracleAttestationHook hook) { m_attestation_hook = std::move(hook); }
    [[nodiscard]] SessionTickDigest ComputeStateDigest() const;
    [[nodiscard]] u64 TickCount() const noexcept { return m_tick_count; }
    [[nodiscard]] u64 CutEpoch() const noexcept { return m_cut_epoch; }

private:
    void SyncSubsystemPolicies();
    [[nodiscard]] ::core::Expected<void, Str> ApplyScriptPacks(data::PrototypeCatalog& catalog,
                                                               const sdk::HostServiceTable* services,
                                                               ::core::Span<const sdk::StrView> requested);
    void BindInternalServices();
    void RefreshActorSnapshot() noexcept;

    void StepTitle(const SessionInput& input);
    void StepField(const SessionInput& input);
    void StepFieldNavigation(const SessionInput& input);
    void StepVoyage(const SessionInput& input, bool holy_mantle, bool bell_collar);
    void StepOverland(const SessionInput& input, bool holy_mantle, bool bell_collar);
    void Trade(const data::ShopPrototype& shop, data::ShopStockEntry item, u32 stock_count);
    bool AcceptBattleInput(const SessionInput& input);
    void HashPhaseState(::core::SHA256Hasher& h) const;
    void StepFieldControl(const SessionInput& input);
    void StepFieldWalk(const SessionInput& input);
    void StepDialogue(const SessionInput& input);
    void LeaveCamp();
    void StepCampItem(const SessionInput& input);
    void UpdateCampMenu(const SessionInput& input);
    void ConfirmCampCommand();
    void FinishBattle();
    void StepShop(const SessionInput& input);
    [[nodiscard]] std::vector<SpellImpact> StepBattle(const SessionInput& input);
    void StepWorldMap(const SessionInput& input);
    void StepFishing(const SessionInput& input);
    void StepFairyVillage(const SessionInput& input);
    void StepCutscene(const SessionInput& input);
    void StepEnding(const SessionInput& input);

    EnhancementPolicy m_policy = kEnhancedPolicy;
    sim::SimRuntime m_runtime{};
    sim::LuauHost m_luau;
    std::unique_ptr<sim::PrototypeDb> m_pack_base;
    data::PrototypeCatalog m_catalog{};
    ::core::i18n::LocalizationCatalog m_i18n_catalog{};
    modding::SpriteExtensionRegistry m_sprite_extensions{};

    sim_rules::RuleEngine m_rules{};
    sim_party::PartySimulationState m_party{};
    sim_world::PhaseStack m_phases{sim_world::GamePhase::Title};
    sim_world::WorldNavigator m_world{};
    sim_world::DialogueStepper m_dialogue{};
    sim_battle::BattleMachine m_battle{};
    sim_minigames::FishingSim m_fishing{};
    sim_minigames::FairyVillageSim m_fairy_village{};
    sim_field::FieldEngine m_field{};
    Opt<sim_field::TransitionRequest> m_transition{};
    u32 m_walk_ticks = 0u;
    sim_rules::DeterministicRng m_rng{0xB0F30001u};

    SceneProjector m_scene_projector{};
    ShadowProjector m_shadow_projector{};
    AudioUiProjector m_audio_ui_projector{};

    SceneActorStateSnapshot m_prev_actors{.cut_epoch = 1u};
    SceneActorStateSnapshot m_curr_actors{.cut_epoch = 1u};
    std::vector<ChrysmCrystalProp> m_chrysm_props{};
    std::vector<DragonGeneProp> m_dragon_gene_props{};
    std::vector<sim_field::AudioCue> m_pending_field_audio{};
    std::vector<sim_minigames::FishingAudioCue> m_pending_fishing_audio{};

    TitlePhaseState m_title_state{};
    CampPhaseState m_camp_state{};
    ShopPhaseState m_shop_state{};
    BattlePhaseState m_battle_state{};
    WorldMapPhaseState m_world_map_state{};
    FairyVillagePhaseState m_fairy_village_state{};
    CutscenePhaseState m_cutscene_state{};
    EndingPhaseState m_ending_state{};

    u64 m_tick_count = 0u;
    u64 m_cut_epoch = 1u;
    f64 m_accumulator_sec = 0.0;
    u32 m_active_shop_id = 0u;
    f32 m_time_of_day = kInitialTimeOfDay;
    bool m_interior = false;
    OracleAttestationHook m_attestation_hook{};
};

} // namespace bof3::view
