#pragma once

#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <bof3/scenario_state.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/world.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "area_transition.hpp"
#include "battle_controller.hpp"
#include "camera/camera.hpp"
#include "field_controller.hpp"
#include "menu/config_window.hpp"
#include "menu/name_entry.hpp"
#include "menu/start_screen.hpp"
#include "menus_and_world.hpp"
#include "movie_controller.hpp"
#include "runtime_state.hpp"
#include "sys/fade.hpp"
#include "sys/flags.hpp"
#include "sys/input.hpp"
#include "title/title_screen.hpp"

namespace bof3 {

using namespace core;
using core::Str;

// Root EnTT ctx() runtime owning all live BOF3 state across module reloads (zero mutable globals).
class Runtime {
public:
    explicit Runtime(sim::HostBridge& host) : m_host(host) {}

    void BindRender(sim::EventBus& bus) {
        m_render_subscription = bus.Connect<sim::RenderExtractEvent, &Runtime::OnRenderExtract>(*this);
    }
    void Start(bool is_reload);
    void Suspend();
    void Tick(f64 dt);
    void Render() const;
    void OnRenderExtract(const sim::RenderExtractEvent& event) const;

    // Explicit mode transition entry points (used by field actions, scripts, and E2E tests).
    void SetFeatureFlags(const RuntimeFeatureFlags& flags);
    void SetUiTheme(UiThemeMode theme);
    void AttachUiBridgeSink(IUiBridgeSink* sink);
    void RequestMovie(const MovieRequest& request, GameMode return_mode);
    void RequestAreaLoad(const AreaLoadRequest& request);
    void RequestDialogue(const DialogueRequest& request);
    void RequestBattle(const BattleRequest& request);
    void RequestShop(const ShopRequest& request);
    void RequestInn(const InnRequest& request);
    void RequestWorldMap();
    void RequestCamp();
    void RequestGameOver();
    [[nodiscard]] bool SaveToSlot(u32 slot_index);
    [[nodiscard]] bool LoadFromSlot(u32 slot_index);

    [[nodiscard]] GameMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] u32 AreaIndex() const noexcept { return m_area_index; }
    [[nodiscard]] u32 SceneId() const noexcept { return m_scene_id; }
    [[nodiscard]] u32 SceneStep() const noexcept { return m_scene_step; }
    [[nodiscard]] const Str& HeroName() const noexcept { return m_hero_name; }
    [[nodiscard]] const FieldCamera& Camera() const noexcept { return m_camera; }
    [[nodiscard]] const GameOptions& Options() const noexcept { return m_options; }
    [[nodiscard]] const RuntimeFeatureFlags& FeatureFlags() const noexcept { return m_features; }
    [[nodiscard]] const RuntimeSessionState& Session() const noexcept { return m_session; }
    [[nodiscard]] RuntimeSessionState& MutableSession() noexcept { return m_session; }
    [[nodiscard]] const BattleController& Battle() const noexcept { return m_battle; }
    [[nodiscard]] BattleController& MutableBattle() noexcept { return m_battle; }
    [[nodiscard]] const FieldController& Field() const noexcept { return m_field; }
    [[nodiscard]] const MenusAndWorldController& Menus() const noexcept { return m_menus; }
    [[nodiscard]] const AreaTransitionController& AreaLoader() const noexcept { return m_area_loader; }
    [[nodiscard]] const MovieController& Movie() const noexcept { return m_movie; }
    [[nodiscard]] MovieController& MutableMovie() noexcept { return m_movie; }
    [[nodiscard]] const UiBridgeController& UiBridge() const noexcept { return m_menus.UiBridge(); }
    [[nodiscard]] UiBridgeController& MutableUiBridge() noexcept { return m_menus.UiBridge(); }
    [[nodiscard]] const AudioCueRing& AudioCues() const noexcept { return m_menus.CueRing(); }
    [[nodiscard]] AudioCueRing& MutableAudioCues() noexcept { return m_menus.CueRing(); }
    [[nodiscard]] sim::SimWorld& GameWorld() noexcept { return m_world; }

private:
    void ApplyFeatureFlags();
    void EmitCue(AudioCueKind kind, u32 tag = 0u);
    void SyncUiBridgeForMode(const GameContent& content, bool force_party_sync);
    [[nodiscard]] bool TickMovie(u32 pressed, f64 dt);
    void EnterNewGame(const GameContent& content);
    void TickMode(const GameContent& content, u32 repeated, u32 pressed, f64 dt);
    void TickFrontendMode(const GameContent& content, u32 repeated, u32 pressed);
    void TickOverlayMode(const GameContent& content, u32 repeated, u32 pressed);
    void TickBattleMode(const GameContent& content, u32 repeated, u32 pressed, f64 dt);
    void RouteFieldAction(const FieldAction& action, const GameContent& content);
    void RouteOverlayResult(OverlayResult result, const GameContent& content);
    void RenderMode(sim::RenderFrameOutput& frame, const GameContent& content, Span<const sim::RenderImage> art,
                    f32 ratio) const;
    void RenderFrontendOrWorld(sim::RenderFrameOutput& frame, const GameContent& content,
                               Span<const sim::RenderImage> art, f32 ratio) const;
    void RenderOverlayOrBattle(sim::RenderFrameOutput& frame, const GameContent& content,
                               Span<const sim::RenderImage> art, f32 ratio) const;
    [[nodiscard]] const FieldMap* CurrentArea(const GameContent& content) const noexcept;
    [[nodiscard]] OverlayTickArgs MakeOverlayArgs(const GameContent& content) noexcept;
    [[nodiscard]] BattleContextArgs MakeBattleArgs() noexcept;

    sim::HostBridge& m_host;
    sim::SimWorld m_world{};
    sim::EventSubscription m_render_subscription;

    GameMode m_mode = GameMode::Title;
    RuntimeFeatureFlags m_features{};
    RuntimeSessionState m_session{};

    TitleScreen m_title{};
    StartScreen m_start_screen{};
    NameEntry m_name_entry{};
    ConfigWindow m_config_window{};
    AreaTransitionController m_area_loader{};
    FieldController m_field{};
    BattleController m_battle{};
    MenusAndWorldController m_menus{};
    MovieController m_movie{};

    GameOptions m_options{};
    InputRepeat m_input_repeat{};
    FlagStore m_flags{};
    FieldStory m_story{};
    ScenarioState m_scenario{};
    FadeState m_fade{};
    FieldCamera m_camera{};

    GameMode m_movie_return_mode = GameMode::Title;
    GameMode m_last_synced_mode = GameMode::Title;
    Str m_hero_name{"Ryu"};
    u32 m_area_index = 0u;
    u32 m_scene_id = 0u;
    u32 m_scene_step = 0u;
    u64 m_tick_count = 0u;
    u64 m_reload_count = 0u;
    f64 m_sim_seconds = 0.0;
};

} // namespace bof3
