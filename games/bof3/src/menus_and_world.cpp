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

} // namespace

void MenusAndWorldController::Reset() noexcept {
    m_menu_ui.reset();
    m_menu_vm = {};
    m_dialogue = {};
    m_shop = {};
    m_inn = {};
    m_pending_warp = {};
    m_menu_page = FieldMenuPage::Status;
    m_camp_action = CampAction::Rest;
    m_shop_action = ShopAction::Buy;
    m_inn_phase = InnPhase::Prompt;
    m_gameover_option = GameOverOption::Continue;
    m_save_slot_cursor = 0u;
    m_dialogue_choice = 0u;
    m_world_map_cursor = 0u;
    m_inn_rest_ticks = 0u;
}

void MenusAndWorldController::OpenContinueLoad(u32 slot_count) {
    m_save_slot_count = std::max(1u, slot_count);
    m_save_slot_cursor %= m_save_slot_count;
}

void MenusAndWorldController::OpenDialogue(const DialogueRequest& req) {
    m_dialogue = req;
    m_dialogue_choice = 0u;
}

void MenusAndWorldController::OpenFieldMenu(const entt::registry& reg, const RuntimeSessionState& session) {
    if (m_menu_ui == nullptr) m_menu_ui = std::make_unique<systems::ClassicMenuUI>();
    m_menu_vm = systems::BuildMenuViewModel(reg, session.roster, &session.inventory);
    m_menu_ui->Sync(m_menu_vm);
    m_menu_page = FieldMenuPage::Status;
}

void MenusAndWorldController::OpenWorldMap() {
    m_world_map_cursor = 0u;
}

void MenusAndWorldController::OpenCamp() {
    m_camp_action = CampAction::Rest;
}

void MenusAndWorldController::OpenShop(const ShopRequest& req) {
    m_shop = req;
    if (m_shop.offers.empty()) {
        m_shop.offers.push_back({kHerbItemId, "Herb", kDefaultHerbPriceZenny});
        m_shop.offers.push_back({kAntidoteItemId, "Antidote", kDefaultAntidotePriceZenny});
    }
    m_shop_action = ShopAction::Buy;
}

void MenusAndWorldController::OpenInn(const InnRequest& req) {
    m_inn = req;
    if (m_inn.title.empty()) m_inn.title = "Inn";
    m_inn_phase = InnPhase::Prompt;
    m_inn_rest_ticks = 0u;
}

void MenusAndWorldController::OpenGameOver() {
    m_gameover_option = GameOverOption::Continue;
}

OverlayResult MenusAndWorldController::TickContinueLoad(u32 repeated, u32 pressed, const RuntimeSessionState& session) {
    const u32 count = static_cast<u32>(std::max<usize>(1u, session.save_slots.size()));
    m_save_slot_cursor = WrapCursor(m_save_slot_cursor, count, repeated);
    if ((pressed & sim::HostInputCancel) != 0u) return OverlayResult::ReturnStartMenu;
    if ((pressed & sim::HostInputConfirm) != 0u) return OverlayResult::LoadRequested;
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickDialogue(u32 repeated, u32 pressed) {
    if (!m_dialogue.choices.empty()) {
        m_dialogue_choice = WrapCursor(m_dialogue_choice, static_cast<u32>(m_dialogue.choices.size()), repeated);
    }
    if ((pressed & (sim::HostInputConfirm | sim::HostInputCancel)) != 0u) return OverlayResult::ReturnField;
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickFieldMenu(u32 repeated, u32 pressed, const entt::registry& reg,
                                                     const RuntimeSessionState& session) {
    m_menu_page = static_cast<FieldMenuPage>(WrapCursor(static_cast<u32>(m_menu_page), kMenuPageCount, repeated));
    if (m_menu_ui != nullptr) {
        m_menu_vm = systems::BuildMenuViewModel(reg, session.roster, &session.inventory);
        m_menu_ui->Sync(m_menu_vm);
    }
    if ((pressed & sim::HostInputCancel) != 0u) return OverlayResult::ReturnField;
    if ((pressed & sim::HostInputConfirm) != 0u) {
        if (m_menu_page == FieldMenuPage::Config) return OverlayResult::OpenConfig;
        if (m_menu_page == FieldMenuPage::WorldMap) return OverlayResult::OpenWorldMap;
        if (m_menu_page == FieldMenuPage::Camp) return OverlayResult::OpenCamp;
    }
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickWorldMap(u32 repeated, u32 pressed, const GameContent& content) {
    const u32 count = static_cast<u32>(std::max<usize>(1u, content.areas.size()));
    m_world_map_cursor = WrapCursor(m_world_map_cursor, count, repeated);
    if ((pressed & sim::HostInputCancel) != 0u) return OverlayResult::ReturnField;
    if ((pressed & sim::HostInputConfirm) != 0u) {
        m_pending_warp = {};
        m_pending_warp.area_id = !content.areas.empty()
                                     ? content.areas[m_world_map_cursor % content.areas.size()].area_id
                                     : Str(kDefaultStartAreaId);
        m_pending_warp.spawn_pos = kNewGameStartPos;
        m_pending_warp.loading_ticks = 1u;
        return OverlayResult::RequestWarp;
    }
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickCamp(u32 repeated, u32 pressed, OverlayTickArgs& args) {
    m_camp_action = static_cast<CampAction>(WrapCursor(static_cast<u32>(m_camp_action), kCampActionCount, repeated));
    if ((pressed & sim::HostInputCancel) != 0u) return OverlayResult::ReturnField;
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    switch (m_camp_action) {
    case CampAction::Rest:
        (void)systems::ApplyPostBattleRecovery(args.world.Registry(), args.session.roster, systems::RecoveryMode::Full,
                                               systems::BattleOutcome::Victory);
        return OverlayResult::Stay;
    case CampAction::Save:
        return OverlayResult::SaveRequested;
    case CampAction::Config:
        return OverlayResult::OpenConfig;
    case CampAction::ReturnField:
        return OverlayResult::ReturnField;
    }
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickShop(u32 repeated, u32 pressed, RuntimeSessionState& session) {
    m_shop_action = static_cast<ShopAction>(WrapCursor(static_cast<u32>(m_shop_action), kShopActionCount, repeated));
    if ((pressed & sim::HostInputCancel) != 0u) return OverlayResult::ReturnField;
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    const i64 buy_price =
        systems::ScaleEconomyPrice({.value = kDefaultHerbPriceZenny, .kind = systems::EconomyKind::ShopBuy});
    const i64 sell_price =
        systems::ScaleEconomyPrice({.value = kDefaultHerbPriceZenny / 2, .kind = systems::EconomyKind::ShopSell});
    if (m_shop_action == ShopAction::Buy && session.inventory.currency >= buy_price) {
        session.inventory.currency -= buy_price;
        (void)systems::AddStack(session.inventory, kHerbItemId, 1);
    } else if (m_shop_action == ShopAction::Sell && systems::RemoveStack(session.inventory, kHerbItemId, 1)) {
        session.inventory.currency += sell_price;
    } else if (m_shop_action == ShopAction::Exit) {
        return OverlayResult::ReturnField;
    }
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickInn(u32 pressed, OverlayTickArgs& args) {
    if (m_inn_phase == InnPhase::Prompt) {
        if ((pressed & sim::HostInputCancel) != 0u) return OverlayResult::ReturnField;
        if ((pressed & sim::HostInputConfirm) != 0u) {
            const i64 cost =
                systems::ScaleEconomyPrice({.value = m_inn.base_cost, .kind = systems::EconomyKind::InnCost});
            if (args.session.inventory.currency >= cost) {
                args.session.inventory.currency -= cost;
                m_inn_phase = InnPhase::Resting;
                m_inn_rest_ticks = kInnRestDurationTicks;
                args.fade.Start(FadeKind::BlackOut, kInnFadeFrames);
            }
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
        return OverlayResult::Stay;
    }
    if ((pressed & (sim::HostInputConfirm | sim::HostInputCancel)) != 0u) return OverlayResult::ReturnField;
    return OverlayResult::Stay;
}

OverlayResult MenusAndWorldController::TickGameOver(u32 repeated, u32 pressed, const RuntimeSessionState& session) {
    m_gameover_option =
        static_cast<GameOverOption>(WrapCursor(static_cast<u32>(m_gameover_option), kGameOverOptionCount, repeated));
    if ((pressed & sim::HostInputConfirm) == 0u) return OverlayResult::Stay;
    if (m_gameover_option == GameOverOption::Continue) {
        const bool any_save =
            std::ranges::any_of(session.save_slots, [](const SaveSlotRecord& s) { return s.occupied; });
        return any_save ? OverlayResult::OpenContinueLoad : OverlayResult::ReturnStartMenu;
    }
    return OverlayResult::ReturnTitle;
}

} // namespace bof3
