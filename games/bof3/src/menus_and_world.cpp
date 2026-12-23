#include "menus_and_world.hpp"

#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/post_battle_recovery.hpp>

#include <algorithm>

namespace bof3 {
namespace {

constexpr u32 kMenuPageCount = 10u;
constexpr u32 kCampActionCount = 4u;
constexpr u32 kShopActionCount = 3u;
constexpr u32 kGameOverOptionCount = 2u;
constexpr u32 kInnRestDurationTicks = 4u;
constexpr u32 kInnFadeFrames = 12u;
constexpr core::StrID kHerbItemId{"item.herb"};
constexpr core::StrID kAntidoteItemId{"item.antidote"};

[[nodiscard]] u32 WrapCursor(u32 current, u32 count, u32 repeated) noexcept {
    if (count == 0u) return 0u;
    if ((repeated & sim::HostInputDown) != 0u) return (current + 1u) % count;
    if ((repeated & sim::HostInputUp) != 0u) return (current + count - 1u) % count;
    return current;
}

template <class Enum>
[[nodiscard]] Enum StepCursor(Enum cur, u32 count, u32 repeated, sim::EventBus* bus, AudioCueRing* ring) {
    const auto prev = static_cast<u32>(cur);
    const u32 next = WrapCursor(prev, count, repeated);
    if (next != prev) EmitAudioCue(bus, ring, AudioCueKind::MenuCursor, next);
    return static_cast<Enum>(next);
}

} // namespace

void MenusAndWorldController::EmitCue(AudioCueKind kind, u32 tag, sim::EventBus* fallback_bus) {
    EmitAudioCue(m_event_bus != nullptr ? m_event_bus : fallback_bus, &m_cue_ring, kind, tag);
}
void MenusAndWorldController::SyncDialogueBridge() {
    if (!m_ui_bridge.IsEnabled()) return;
    m_ui_bridge.SyncDialogue(m_dialogue_ctrl.Frame(), m_dialogue_ctrl.VisiblePageText(),
                             m_dialogue_ctrl.ChoiceLabels());
}
void MenusAndWorldController::Reset() noexcept {
    m_menu_ui.reset();
    m_menu_vm = {};
    m_dialogue_ctrl.Reset();
    m_ui_bridge.Reset();
    m_cue_ring.Clear();
    m_dialogue = {};
    m_shop = {};
    m_inn = {};
    m_pending_warp = {};
    m_menu_page = FieldMenuPage::Status;
    m_camp_action = CampAction::Rest;
    m_shop_action = ShopAction::Buy;
    m_inn_phase = InnPhase::Prompt;
    m_gameover_option = GameOverOption::Continue;
    m_save_slot_cursor = m_world_map_cursor = m_inn_rest_ticks = 0u;
}

void MenusAndWorldController::OpenContinueLoad(u32 slot_count) {
    m_save_slot_count = std::max(1u, slot_count);
    m_save_slot_cursor %= m_save_slot_count;
}

void MenusAndWorldController::OpenDialogue(const DialogueRequest& req) {
    m_dialogue = req;
    m_dialogue_ctrl.OpenRequest(req, m_event_bus, &m_cue_ring);
    SyncDialogueBridge();
}

bool MenusAndWorldController::OpenDialogueStory(DialogueStory story, StrView locale) {
    if (!m_dialogue_ctrl.OpenStory(std::move(story), m_event_bus, &m_cue_ring, locale)) return false;
    const DialogueFrame& frame = m_dialogue_ctrl.Frame();
    m_dialogue = {Str(frame.speaker), Str(frame.text), m_dialogue_ctrl.ChoiceLabels()};
    SyncDialogueBridge();
    return true;
}

void MenusAndWorldController::OpenFieldMenu(const entt::registry& reg, const RuntimeSessionState& session) {
    if (m_menu_ui == nullptr) m_menu_ui = std::make_unique<systems::ClassicMenuUI>();
    m_menu_vm = systems::BuildMenuViewModel(reg, session.roster, &session.inventory);
    m_menu_ui->Sync(m_menu_vm);
    m_menu_page = FieldMenuPage::Status;
    m_ui_bridge.SyncFieldMenu(reg, session);
}

void MenusAndWorldController::OpenWorldMap() {
    m_world_map_cursor = 0u;
}
void MenusAndWorldController::OpenCamp() {
    m_camp_action = CampAction::Rest;
    EmitCue(AudioCueKind::CampOpen);
}
void MenusAndWorldController::OpenGameOver() {
    m_gameover_option = GameOverOption::Continue;
    EmitCue(AudioCueKind::GameOver);
}

void MenusAndWorldController::OpenShop(const ShopRequest& req) {
    m_shop = req;
    if (m_shop.offers.empty()) {
        m_shop.offers = {{kHerbItemId, "Herb", kDefaultHerbPriceZenny},
                         {kAntidoteItemId, "Antidote", kDefaultAntidotePriceZenny}};
    }
    m_shop_action = ShopAction::Buy;
}

void MenusAndWorldController::OpenInn(const InnRequest& req) {
    m_inn = req;
    if (m_inn.title.empty()) m_inn.title = "Inn";
    m_inn_phase = InnPhase::Prompt;
    m_inn_rest_ticks = 0u;
}
OverlayResult MenusAndWorldController::TickContinueLoad(u32 repeated, u32 pressed, const RuntimeSessionState& session) {
    const u32 count = static_cast<u32>(std::max<usize>(1u, session.save_slots.size()));
    m_save_slot_cursor = StepCursor(m_save_slot_cursor, count, repeated, m_event_bus, &m_cue_ring);
    if ((pressed & sim::HostInputCancel) != 0u) {
        EmitCue(AudioCueKind::MenuCancel);
        return OverlayResult::ReturnStartMenu;
    }
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    EmitCue(AudioCueKind::MenuConfirm, m_save_slot_cursor);
    return OverlayResult::LoadRequested;
}

OverlayResult MenusAndWorldController::TickDialogue(u32 repeated, u32 pressed, f32 dt_sec) {
    if (m_dialogue_ctrl.Tick(repeated, pressed, dt_sec, m_event_bus, &m_cue_ring) == DialogueStepOutcome::Closed) {
        return OverlayResult::ReturnField;
    }
    const DialogueFrame& frame = m_dialogue_ctrl.Frame();
    m_dialogue = {Str(frame.speaker), Str(frame.text), m_dialogue_ctrl.ChoiceLabels()};
    SyncDialogueBridge();
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickFieldMenu(u32 repeated, u32 pressed, const entt::registry& reg,
                                                     const RuntimeSessionState& session) {
    const FieldMenuPage prev = m_menu_page;
    m_menu_page = static_cast<FieldMenuPage>(WrapCursor(static_cast<u32>(m_menu_page), kMenuPageCount, repeated));
    if (m_menu_page != prev) EmitCue(AudioCueKind::MenuTab, static_cast<u32>(m_menu_page));
    if (m_menu_ui != nullptr) {
        m_menu_vm = systems::BuildMenuViewModel(reg, session.roster, &session.inventory);
        m_menu_ui->Sync(m_menu_vm);
    }
    m_ui_bridge.SyncFieldMenu(reg, session);
    if ((pressed & sim::HostInputCancel) != 0u) {
        EmitCue(AudioCueKind::MenuCancel);
        return OverlayResult::ReturnField;
    }
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    if (m_menu_page == FieldMenuPage::Config || m_menu_page == FieldMenuPage::WorldMap ||
        m_menu_page == FieldMenuPage::Camp) {
        EmitCue(AudioCueKind::MenuConfirm, static_cast<u32>(m_menu_page));
        if (m_menu_page == FieldMenuPage::Config) return OverlayResult::OpenConfig;
        if (m_menu_page == FieldMenuPage::WorldMap) return OverlayResult::OpenWorldMap;
        return OverlayResult::OpenCamp;
    }
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickWorldMap(u32 repeated, u32 pressed, const GameContent& content) {
    const u32 count = static_cast<u32>(std::max<usize>(1u, content.areas.size()));
    m_world_map_cursor = StepCursor(m_world_map_cursor, count, repeated, m_event_bus, &m_cue_ring);
    if ((pressed & sim::HostInputCancel) != 0u) {
        EmitCue(AudioCueKind::MenuCancel);
        return OverlayResult::ReturnField;
    }
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    EmitCue(AudioCueKind::MenuConfirm, m_world_map_cursor);
    m_pending_warp = {};
    m_pending_warp.area_id = !content.areas.empty() ? content.areas[m_world_map_cursor % content.areas.size()].area_id
                                                    : Str(kDefaultStartAreaId);
    m_pending_warp.spawn_pos = kNewGameStartPos;
    m_pending_warp.loading_ticks = 1u;
    return OverlayResult::RequestWarp;
}

OverlayResult MenusAndWorldController::TickCamp(u32 repeated, u32 pressed, OverlayTickArgs& args) {
    sim::EventBus* bus = m_event_bus != nullptr ? m_event_bus : &args.world.EventsBus();
    m_camp_action = StepCursor(m_camp_action, kCampActionCount, repeated, bus, &m_cue_ring);
    if ((pressed & sim::HostInputCancel) != 0u) {
        EmitCue(AudioCueKind::MenuCancel, 0u, bus);
        return OverlayResult::ReturnField;
    }
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    if (m_camp_action == CampAction::Rest) {
        (void)systems::ApplyPostBattleRecovery(args.world.Registry(), args.session.roster, systems::RecoveryMode::Full,
                                               systems::BattleOutcome::Victory);
        EmitCue(AudioCueKind::CampRest, 0u, bus);
        m_ui_bridge.SyncCamp(args.world.Registry(), args.session, {}, args.sim_seconds);
        return OverlayResult::Stay;
    }
    EmitCue(AudioCueKind::MenuConfirm, static_cast<u32>(m_camp_action), bus);
    if (m_camp_action == CampAction::Save) return OverlayResult::SaveRequested;
    return m_camp_action == CampAction::Config ? OverlayResult::OpenConfig : OverlayResult::ReturnField;
}

OverlayResult MenusAndWorldController::TickShop(u32 repeated, u32 pressed, RuntimeSessionState& session) {
    m_shop_action = StepCursor(m_shop_action, kShopActionCount, repeated, m_event_bus, &m_cue_ring);
    if ((pressed & sim::HostInputCancel) != 0u) {
        EmitCue(AudioCueKind::MenuCancel);
        return OverlayResult::ReturnField;
    }
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    const i64 buy_price =
        systems::ScaleEconomyPrice({.value = kDefaultHerbPriceZenny, .kind = systems::EconomyKind::ShopBuy});
    const i64 sell_price =
        systems::ScaleEconomyPrice({.value = kDefaultHerbPriceZenny / 2, .kind = systems::EconomyKind::ShopSell});
    const bool buy_ok = m_shop_action == ShopAction::Buy && session.inventory.currency >= buy_price;
    if (buy_ok) {
        session.inventory.currency -= buy_price;
        (void)systems::AddStack(session.inventory, kHerbItemId, 1);
        EmitCue(AudioCueKind::ShopBuy, static_cast<u32>(buy_price));
        m_ui_bridge.SyncShop(m_shop, session, false);
    } else if (m_shop_action == ShopAction::Buy) {
        EmitCue(AudioCueKind::ShopInsufficient, static_cast<u32>(buy_price));
    } else if (m_shop_action == ShopAction::Sell && systems::RemoveStack(session.inventory, kHerbItemId, 1)) {
        session.inventory.currency += sell_price;
        EmitCue(AudioCueKind::ShopSell, static_cast<u32>(sell_price));
        m_ui_bridge.SyncShop(m_shop, session, false);
    } else if (m_shop_action == ShopAction::Sell) {
        EmitCue(AudioCueKind::ShopInsufficient, 0u);
    } else if (m_shop_action == ShopAction::Exit) {
        EmitCue(AudioCueKind::MenuConfirm, static_cast<u32>(m_shop_action));
        return OverlayResult::ReturnField;
    }
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickInn(u32 pressed, OverlayTickArgs& args) {
    sim::EventBus* bus = &args.world.EventsBus();
    if (m_inn_phase == InnPhase::Prompt) {
        if ((pressed & sim::HostInputCancel) != 0u) {
            EmitCue(AudioCueKind::MenuCancel, 0u, bus);
            return OverlayResult::ReturnField;
        }
        if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
        const i64 cost = systems::ScaleEconomyPrice({.value = m_inn.base_cost, .kind = systems::EconomyKind::InnCost});
        if (args.session.inventory.currency >= cost) {
            args.session.inventory.currency -= cost;
            m_inn_phase = InnPhase::Resting;
            m_inn_rest_ticks = kInnRestDurationTicks;
            args.fade.Start(FadeKind::BlackOut, kInnFadeFrames);
            EmitCue(AudioCueKind::InnRest, static_cast<u32>(cost), bus);
        } else {
            EmitCue(AudioCueKind::ShopInsufficient, static_cast<u32>(cost), bus);
        }
        return OverlayResult::Stay;
    }
    if (m_inn_phase == InnPhase::Resting) {
        if (m_inn_rest_ticks > 0u) {
            --m_inn_rest_ticks;
            return OverlayResult::Stay;
        }
        (void)systems::ApplyPostBattleRecovery(args.world.Registry(), args.session.roster, systems::RecoveryMode::Full,
                                               systems::BattleOutcome::Victory);
        args.fade.Start(FadeKind::BlackIn, kInnFadeFrames);
        m_inn_phase = InnPhase::Complete;
        EmitCue(AudioCueKind::InnFanfare, 0u, bus);
        return OverlayResult::Stay;
    }
    if ((pressed & (sim::HostInputConfirm | sim::HostInputCancel)) == 0u) return OverlayResult::Stay;
    EmitCue((pressed & sim::HostInputConfirm) != 0u ? AudioCueKind::MenuConfirm : AudioCueKind::MenuCancel, 0u, bus);
    return OverlayResult::ReturnField;
}

OverlayResult MenusAndWorldController::TickGameOver(u32 repeated, u32 pressed, const RuntimeSessionState& session) {
    m_gameover_option = StepCursor(m_gameover_option, kGameOverOptionCount, repeated, m_event_bus, &m_cue_ring);
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    EmitCue(AudioCueKind::MenuConfirm, static_cast<u32>(m_gameover_option));
    if (m_gameover_option == GameOverOption::Continue) {
        const bool any_save =
            std::ranges::any_of(session.save_slots, [](const SaveSlotRecord& s) { return s.occupied; });
        return any_save ? OverlayResult::OpenContinueLoad : OverlayResult::ReturnStartMenu;
    }
    return OverlayResult::ReturnTitle;
}

bool MenusAndWorldController::TickSaveHelper(bool ok, u32 slot_index, AudioCueKind ok_cue, OverlayTickArgs& args) {
    EmitCue(ok ? ok_cue : AudioCueKind::SaveLoadFailed, slot_index, &args.world.EventsBus());
    if (ok) m_ui_bridge.SyncSaveSlots(args.session);
    return ok;
}
bool MenusAndWorldController::SaveSlot(u32 slot_index, OverlayTickArgs& args, StrView hero_name) {
    return TickSaveHelper(SaveSlotV2(slot_index, args, hero_name), slot_index, AudioCueKind::SaveSucceeded, args);
}
bool MenusAndWorldController::LoadSlot(u32 slot_index, OverlayTickArgs& args, Str& hero_name_out,
                                       AreaLoadRequest& warp_out) {
    return TickSaveHelper(LoadSlotV2(slot_index, args, hero_name_out, warp_out), slot_index,
                          AudioCueKind::LoadSucceeded, args);
}

} // namespace bof3
