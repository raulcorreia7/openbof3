#include "runtime.hpp"

#include <array>
#include <utility>

namespace bof3 {
namespace {

[[nodiscard]] constexpr UiScreenKind ScreenForMode(GameMode mode) noexcept {
    constexpr std::array<UiScreenKind, static_cast<usize>(GameMode::GameOver) + 1u> kScreens{
        UiScreenKind::Title,           // Title
        UiScreenKind::Title,           // StartMenu
        UiScreenKind::Title,           // ContinueLoad
        UiScreenKind::Title,           // NameEntry
        UiScreenKind::SettingsAndMods, // Config
        UiScreenKind::FieldHud,        // AreaLoading
        UiScreenKind::FieldHud,        // Field
        UiScreenKind::DialogueOverlay, // Dialogue
        UiScreenKind::FieldHud,        // FieldMenu
        UiScreenKind::BattleHud,       // BattleTransition
        UiScreenKind::BattleHud,       // Battle
        UiScreenKind::BattleHud,       // BattleVictory
        UiScreenKind::FieldHud,        // WorldMap
        UiScreenKind::CampMenu,        // Camp
        UiScreenKind::ShopMenu,        // Shop
        UiScreenKind::CampMenu,        // Inn
        UiScreenKind::Title,           // GameOver
    };
    const auto idx = static_cast<usize>(mode);
    return idx < kScreens.size() ? kScreens[idx] : UiScreenKind::FieldHud;
}

} // namespace

void Runtime::ApplyFeatureFlags() {
    m_menus.AttachEventBus(m_features.enable_audio_cues ? &m_world.EventsBus() : nullptr);
    m_menus.UiBridge().SetEnabled(m_features.enable_ui_bridge);
    if (!m_features.enable_movies && m_movie.State() == MovieState::Playing) {
        m_movie.Stop();
        m_mode = m_movie_return_mode;
    }
}

void Runtime::EmitCue(AudioCueKind kind, u32 tag) {
    if (!m_features.enable_audio_cues) return;
    EmitAudioCue(&m_world.EventsBus(), &m_menus.CueRing(), kind, tag);
}

void Runtime::SyncUiBridgeForMode(const GameContent& content, bool force_party_sync) {
    m_last_synced_mode = m_mode;
    if (!m_features.enable_ui_bridge) return;
    UiBridgeController& ui = m_menus.UiBridge();
    if (!ui.IsEnabled()) return;
    ui.SetActiveScreen(ScreenForMode(m_mode));
    const FieldMap* area = CurrentArea(content);
    StrView area_name{};
    if (area != nullptr) {
        area_name = area->display_name.empty() ? StrView{area->area_id} : StrView{area->display_name};
    }
    if (m_mode == GameMode::ContinueLoad) {
        ui.SyncSaveSlots(m_session);
        return;
    }
    if (force_party_sync && (m_mode == GameMode::Field || m_mode == GameMode::FieldMenu)) {
        ui.SyncFieldMenu(m_world.Registry(), m_session, area_name, m_sim_seconds);
        return;
    }
    if (force_party_sync && m_mode == GameMode::Camp) {
        ui.SyncCamp(m_world.Registry(), m_session, area_name, m_sim_seconds);
        return;
    }
    (void)ui.FlushIfDirty();
}

void Runtime::SetFeatureFlags(const RuntimeFeatureFlags& flags) {
    m_features = flags;
    ApplyFeatureFlags();
}

void Runtime::SetUiTheme(UiThemeMode theme) {
    m_menus.UiBridge().SetTheme(theme);
}

void Runtime::AttachUiBridgeSink(IUiBridgeSink* sink) {
    m_menus.UiBridge().AttachSink(sink);
}

void Runtime::RequestMovie(const MovieRequest& request, GameMode return_mode) {
    m_movie_return_mode = return_mode;
    if (!m_features.enable_movies) {
        m_movie.Reset();
        m_mode = return_mode;
        return;
    }
    (void)m_movie.Begin(request);
}

void Runtime::RequestAreaLoad(const AreaLoadRequest& request) {
    const GameContent& content = GetGameContent(m_host);
    m_area_loader.BeginLoad(content, request);
    m_mode = GameMode::AreaLoading;
    EmitCue(AudioCueKind::DoorWarp, request.scene_id);
}

void Runtime::RequestDialogue(const DialogueRequest& request) {
    if (!m_features.enable_dialogue) return;
    m_menus.OpenDialogue(request);
    m_mode = GameMode::Dialogue;
}

void Runtime::RequestBattle(const BattleRequest& request) {
    m_battle.BeginTransition(request, m_fade);
    m_mode = GameMode::BattleTransition;
    EmitCue(AudioCueKind::BattleStart, request.encounter_id);
}

void Runtime::RequestShop(const ShopRequest& request) {
    m_menus.OpenShop(request);
    m_mode = GameMode::Shop;
}

void Runtime::RequestInn(const InnRequest& request) {
    m_menus.OpenInn(request);
    m_mode = GameMode::Inn;
}

void Runtime::RequestWorldMap() {
    m_menus.OpenWorldMap();
    m_mode = GameMode::WorldMap;
}

void Runtime::RequestCamp() {
    m_menus.OpenCamp();
    m_mode = GameMode::Camp;
}

void Runtime::RequestGameOver() {
    m_menus.OpenGameOver();
    m_mode = GameMode::GameOver;
}

bool Runtime::SaveToSlot(u32 slot_index) {
    const GameContent& content = GetGameContent(m_host);
    OverlayTickArgs args = MakeOverlayArgs(content);
    return m_menus.SaveSlot(slot_index, args, m_hero_name);
}

bool Runtime::LoadFromSlot(u32 slot_index) {
    const GameContent& content = GetGameContent(m_host);
    OverlayTickArgs args = MakeOverlayArgs(content);
    AreaLoadRequest warp{};
    Str loaded_name = m_hero_name;
    if (!m_menus.LoadSlot(slot_index, args, loaded_name, warp)) return false;
    m_hero_name = std::move(loaded_name);
    RequestAreaLoad(warp);
    return true;
}

void Runtime::RouteFieldAction(const FieldAction& action, const GameContent& content) {
    (void)content;
    switch (action.kind) {
    case FieldActionKind::None:
        break;
    case FieldActionKind::OpenDialogue:
        RequestDialogue(action.dialogue);
        break;
    case FieldActionKind::OpenFieldMenu:
        m_menus.OpenFieldMenu(m_world.Registry(), m_session);
        m_mode = GameMode::FieldMenu;
        break;
    case FieldActionKind::StartWarp:
        RequestAreaLoad(action.area);
        break;
    case FieldActionKind::StartBattle:
        RequestBattle(action.battle);
        break;
    case FieldActionKind::OpenShop:
        RequestShop(action.shop);
        break;
    case FieldActionKind::OpenInn:
        RequestInn(action.inn);
        break;
    case FieldActionKind::OpenWorldMap:
        RequestWorldMap();
        break;
    case FieldActionKind::OpenCamp:
        RequestCamp();
        break;
    }
}

void Runtime::RouteOverlayResult(OverlayResult result, const GameContent& content) {
    (void)content;
    switch (result) {
    case OverlayResult::Stay:
        break;
    case OverlayResult::ReturnField:
        m_mode = GameMode::Field;
        break;
    case OverlayResult::ReturnStartMenu:
        m_mode = GameMode::StartMenu;
        m_start_screen.Reset();
        break;
    case OverlayResult::ReturnTitle:
        m_mode = GameMode::Title;
        m_title.Reset();
        break;
    case OverlayResult::OpenConfig:
        m_session.pending_config_return_camp = (m_mode == GameMode::Camp);
        m_mode = GameMode::Config;
        m_config_window.Reset();
        break;
    case OverlayResult::OpenCamp:
        RequestCamp();
        break;
    case OverlayResult::OpenWorldMap:
        RequestWorldMap();
        break;
    case OverlayResult::OpenContinueLoad:
        m_menus.OpenContinueLoad(static_cast<u32>(m_session.save_slots.size()));
        m_mode = GameMode::ContinueLoad;
        break;
    case OverlayResult::RequestWarp:
        RequestAreaLoad(m_menus.PendingWarp());
        break;
    case OverlayResult::SaveRequested:
        (void)SaveToSlot(m_session.active_save_slot);
        break;
    case OverlayResult::LoadRequested:
        (void)LoadFromSlot(m_menus.SelectedSaveSlot());
        break;
    }
}

} // namespace bof3
