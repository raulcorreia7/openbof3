#pragma once

// Complete 4-Plane ModernGameSession composing:
//   Plane 1: bof3::data::PrototypeCatalog + core::i18n::LocalizationCatalog + SpriteExtensionRegistry
//   Plane 2: bof3::sim_rules, sim_party, sim_world, sim_battle, sim_minigames, sim_field
//   Plane 3: EnhancementPolicy + sim::LuauHost + sim::SimRuntime
//   Plane 4: bof3::view (SceneProjector, ShadowProjector, AudioUiProjector)
// Features deterministic fixed-tick Step(), read-only interpolated Render(alpha),
// .mcr save/load projection, and lockstep oracle attestation hooks.

#include <bof3/sim/battle/battle_machine.hpp>
#include <bof3/sim/field/field_engine.hpp>
#include <bof3/sim/party/save_projection.hpp>
#include <bof3/view/audio_ui_projector.hpp>
#include <bof3/view/shadow_projector.hpp>
#include <engine/core/sha256.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include <functional>
#include <vector>

namespace bof3::view {

struct SessionInput {
    bool move_active = false;
    u8 move_facing = static_cast<u8>(sim_field::Facing::Down);
    bool dash = false;
    bool confirm = false;
    bool cancel = false;
    sim_minigames::FishingInput fishing{};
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

    // --- Plane 4 projector & prop configuration ---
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

    // --- Deterministic fixed-tick simulation & Fiedler accumulator ---
    void Step(const SessionInput& input = {});
    [[nodiscard]] f64 AdvanceTime(f64 frame_dt_sec, const SessionInput& input = {});

    // --- Pure read-only Plane 4 interpolated rendering (cannot mutate sim state) ---
    [[nodiscard]] ModernRenderFrame Render(f64 alpha, u32 viewport_width = 1280u, u32 viewport_height = 720u) const;
    [[nodiscard]] bool SubmitFrame(const sdk::HostServiceTable& services,
                                   const ModernRenderFrame& frame) const noexcept;

    // --- Save / Load .mcr image round-trip ---
    void ExportSaveImage(sim_party::SaveBlockImage& out) const;
    [[nodiscard]] ::core::Expected<void, Str> ImportSaveImage(const sim_party::SaveBlockImage& image);

    // --- Lockstep oracle attestation ---
    void SetOracleAttestationHook(OracleAttestationHook hook) { m_attestation_hook = std::move(hook); }
    [[nodiscard]] SessionTickDigest ComputeStateDigest() const;
    [[nodiscard]] u64 TickCount() const noexcept { return m_tick_count; }
    [[nodiscard]] u64 CutEpoch() const noexcept { return m_cut_epoch; }

private:
    void SyncSubsystemPolicies();
    void BindInternalServices();

    EnhancementPolicy m_policy = kEnhancedPolicy;
    sim::SimRuntime m_runtime{};
    sim::LuauHost m_luau;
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
    sim_rules::DeterministicRng m_rng{0xB0F30001u};

    SceneProjector m_scene_projector{};
    ShadowProjector m_shadow_projector{};
    AudioUiProjector m_audio_ui_projector{};

    SceneActorStateSnapshot m_prev_actors{};
    SceneActorStateSnapshot m_curr_actors{};
    std::vector<ChrysmCrystalProp> m_chrysm_props{};
    std::vector<DragonGeneProp> m_dragon_gene_props{};
    std::vector<sim_field::AudioCue> m_pending_field_audio{};
    std::vector<sim_minigames::FishingAudioCue> m_pending_fishing_audio{};

    u64 m_tick_count = 0u;
    u64 m_cut_epoch = 1u;
    f64 m_accumulator_sec = 0.0;
    u32 m_active_shop_id = 0u;
    f32 m_time_of_day = 0.35f;
    bool m_interior = false;
    OracleAttestationHook m_attestation_hook{};
};

} // namespace bof3::view
