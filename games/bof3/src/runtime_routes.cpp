#include "runtime.hpp"

#include <utility>

namespace bof3 {

void Runtime::RequestAreaLoad(const AreaLoadRequest& request) {
    const GameContent& content = GetGameContent(m_host);
    m_area_loader.BeginLoad(content, request);
    m_mode = GameMode::AreaLoading;
}

void Runtime::RequestDialogue(const DialogueRequest& request) {
    if (!m_features.enable_dialogue) return;
    m_menus.OpenDialogue(request);
    m_mode = GameMode::Dialogue;
}

void Runtime::RequestBattle(const BattleRequest& request) {
    m_battle.BeginTransition(request, m_fade);
    m_mode = GameMode::BattleTransition;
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
    return MenusAndWorldController::SaveSlotV2(slot_index, args, m_hero_name);
}

bool Runtime::LoadFromSlot(u32 slot_index) {
    const GameContent& content = GetGameContent(m_host);
    OverlayTickArgs args = MakeOverlayArgs(content);
    AreaLoadRequest warp{};
    Str loaded_name = m_hero_name;
    if (!MenusAndWorldController::LoadSlotV2(slot_index, args, loaded_name, warp)) return false;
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
