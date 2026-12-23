#pragma once

#include <bof3/audio_cues.hpp>
#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/systems/ui_contracts.hpp>
#include <engine/sim/world.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "dialogue_controller.hpp"
#include "runtime_state.hpp"
#include "sys/fade.hpp"
#include "sys/flags.hpp"
#include "ui_bridge_controller.hpp"

#include <memory>

namespace bof3 {

enum class FieldMenuPage : u8 {
    Status = 0,
    Items,
    Equip,
    Skills,
    Genes,
    Masters,
    Party,
    Config,
    WorldMap,
    Camp,
};

enum class CampAction : u8 {
    Rest = 0,
    Save,
    Config,
    ReturnField,
};

enum class ShopAction : u8 {
    Buy = 0,
    Sell,
    Exit,
};

enum class InnPhase : u8 {
    Prompt = 0,
    Resting,
    Complete,
};

enum class GameOverOption : u8 {
    Continue = 0,
    ReturnTitle,
};

enum class OverlayResult : u8 {
    Stay = 0,
    ReturnField,
    ReturnStartMenu,
    ReturnTitle,
    OpenConfig,
    OpenCamp,
    OpenWorldMap,
    OpenContinueLoad,
    RequestWarp,
    SaveRequested,
    LoadRequested,
};

struct OverlayTickArgs {
    sim::SimWorld& world;
    const GameContent& content;
    RuntimeSessionState& session;
    const RuntimeFeatureFlags& features;
    FieldStory& story;
    ScenarioState& scenario;
    FlagStore& flags;
    FadeState& fade;
    u32 area_index;
    u32 scene_id;
    u32 scene_step;
    Vec2 position;
    f64 sim_seconds;
};

// Orchestrates ContinueLoad, Dialogue, FieldMenu, WorldMap, Camp, Shop, Inn, and GameOver modes.
class MenusAndWorldController {
public:
    void Reset() noexcept;

    void AttachEventBus(sim::EventBus* bus) noexcept { m_event_bus = bus; }
    [[nodiscard]] AudioCueRing& CueRing() noexcept { return m_cue_ring; }
    [[nodiscard]] const AudioCueRing& CueRing() const noexcept { return m_cue_ring; }

    [[nodiscard]] DialogueController& Dialogue() noexcept { return m_dialogue_ctrl; }
    [[nodiscard]] const DialogueController& Dialogue() const noexcept { return m_dialogue_ctrl; }
    [[nodiscard]] UiBridgeController& UiBridge() noexcept { return m_ui_bridge; }
    [[nodiscard]] const UiBridgeController& UiBridge() const noexcept { return m_ui_bridge; }

    void OpenContinueLoad(u32 slot_count);
    void OpenDialogue(const DialogueRequest& req);
    [[nodiscard]] bool OpenDialogueStory(DialogueStory story, StrView locale = {});
    void OpenFieldMenu(const entt::registry& reg, const RuntimeSessionState& session);
    void OpenWorldMap();
    void OpenCamp();
    void OpenShop(const ShopRequest& req);
    void OpenInn(const InnRequest& req);
    void OpenGameOver();

    [[nodiscard]] OverlayResult TickContinueLoad(u32 repeated, u32 pressed, const RuntimeSessionState& session);
    [[nodiscard]] OverlayResult TickDialogue(u32 repeated, u32 pressed, f32 dt_sec = kDialogueDefaultTickSec);
    [[nodiscard]] OverlayResult TickFieldMenu(u32 repeated, u32 pressed, const entt::registry& reg,
                                              const RuntimeSessionState& session);
    [[nodiscard]] OverlayResult TickWorldMap(u32 repeated, u32 pressed, const GameContent& content);
    [[nodiscard]] OverlayResult TickCamp(u32 repeated, u32 pressed, OverlayTickArgs& args);
    [[nodiscard]] OverlayResult TickShop(u32 repeated, u32 pressed, RuntimeSessionState& session);
    [[nodiscard]] OverlayResult TickInn(u32 pressed, OverlayTickArgs& args);
    [[nodiscard]] OverlayResult TickGameOver(u32 repeated, u32 pressed, const RuntimeSessionState& session);

    void RenderContinueLoad(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                            const RuntimeSessionState& session) const;
    void RenderDialogue(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;
    void RenderFieldMenu(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                         const RuntimeSessionState& session) const;
    void RenderWorldMap(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                        const GameContent& content) const;
    void RenderCamp(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;
    void RenderShop(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                    const RuntimeSessionState& session) const;
    void RenderInn(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;
    void RenderGameOver(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] bool SaveSlot(u32 slot_index, OverlayTickArgs& args, StrView hero_name);
    [[nodiscard]] bool LoadSlot(u32 slot_index, OverlayTickArgs& args, Str& hero_name_out, AreaLoadRequest& warp_out);

    [[nodiscard]] static bool SaveSlotV2(u32 slot_index, OverlayTickArgs& args, StrView hero_name);
    [[nodiscard]] static bool LoadSlotV2(u32 slot_index, OverlayTickArgs& args, Str& hero_name_out,
                                         AreaLoadRequest& warp_out);

    [[nodiscard]] u32 SelectedSaveSlot() const noexcept { return m_save_slot_cursor; }
    [[nodiscard]] FieldMenuPage ActiveMenuPage() const noexcept { return m_menu_page; }
    [[nodiscard]] CampAction SelectedCampAction() const noexcept { return m_camp_action; }
    [[nodiscard]] ShopAction SelectedShopAction() const noexcept { return m_shop_action; }
    [[nodiscard]] InnPhase CurrentInnPhase() const noexcept { return m_inn_phase; }
    [[nodiscard]] GameOverOption SelectedGameOverOption() const noexcept { return m_gameover_option; }
    [[nodiscard]] const AreaLoadRequest& PendingWarp() const noexcept { return m_pending_warp; }
    [[nodiscard]] const DialogueRequest& ActiveDialogue() const noexcept { return m_dialogue; }

private:
    void EmitCue(AudioCueKind kind, u32 tag = 0u, sim::EventBus* fallback_bus = nullptr);
    void SyncDialogueBridge();
    bool TickSaveHelper(bool ok, u32 slot_index, AudioCueKind ok_cue, OverlayTickArgs& args);

    std::unique_ptr<systems::ClassicMenuUI> m_menu_ui;
    systems::MenuViewModel m_menu_vm{};
    DialogueController m_dialogue_ctrl{};
    UiBridgeController m_ui_bridge{};
    AudioCueRing m_cue_ring{};
    sim::EventBus* m_event_bus = nullptr;
    DialogueRequest m_dialogue{};
    ShopRequest m_shop{};
    InnRequest m_inn{};
    AreaLoadRequest m_pending_warp{};
    FieldMenuPage m_menu_page = FieldMenuPage::Status;
    CampAction m_camp_action = CampAction::Rest;
    ShopAction m_shop_action = ShopAction::Buy;
    InnPhase m_inn_phase = InnPhase::Prompt;
    GameOverOption m_gameover_option = GameOverOption::Continue;
    u32 m_save_slot_cursor = 0u;
    u32 m_save_slot_count = static_cast<u32>(kDefaultSaveSlotCount);
    u32 m_world_map_cursor = 0u;
    u32 m_inn_rest_ticks = 0u;
};

} // namespace bof3
