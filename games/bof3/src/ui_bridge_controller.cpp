#include "ui_bridge_controller.hpp"

#include <algorithm>
#include <format>

namespace bof3 {
namespace {

constexpr u64 kSecondsPerMinute = 60u;
constexpr u64 kSecondsPerHour = 3600u;

} // namespace

void UiBridgeController::Reset() noexcept {
    m_menu_ui.reset();
    m_menu_vm = {};
    m_snapshot = {};
    m_snapshot.theme = m_theme;
    m_snapshot.active_screen = m_active_screen;
    m_dirty = false;
}

void UiBridgeController::EnsureMenuAdapter() {
    if (!m_enabled) return;
    const StrView desired = UiThemeModeName(m_theme);
    if (m_menu_ui != nullptr && m_menu_ui->StyleName() == desired) return;
    if (m_theme == UiThemeMode::Classic) {
        m_menu_ui = std::make_unique<systems::ClassicMenuUI>();
    } else {
        m_menu_ui = std::make_unique<systems::ModernMenuUI>();
    }
    m_menu_ui->Sync(m_menu_vm);
}

void UiBridgeController::SetEnabled(bool enabled) {
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    if (!m_enabled) {
        m_menu_ui.reset();
        m_dirty = false;
        return;
    }
    EnsureMenuAdapter();
    m_snapshot.theme = m_theme;
    m_snapshot.active_screen = m_active_screen;
    m_dirty = true;
    if (m_sink != nullptr) {
        m_sink->OnThemeChanged(m_theme);
        m_sink->OnScreenChanged(m_active_screen);
    }
}

void UiBridgeController::SetTheme(UiThemeMode theme) {
    if (m_theme == theme && m_snapshot.theme == theme) return;
    m_theme = theme;
    m_snapshot.theme = theme;
    if (!m_enabled) return;
    EnsureMenuAdapter();
    m_dirty = true;
    if (m_sink != nullptr) m_sink->OnThemeChanged(m_theme);
}

void UiBridgeController::SetActiveScreen(UiScreenKind screen) {
    if (m_active_screen == screen && m_snapshot.active_screen == screen) return;
    m_active_screen = screen;
    m_snapshot.active_screen = screen;
    if (!m_enabled) return;
    m_dirty = true;
    if (m_sink != nullptr) m_sink->OnScreenChanged(m_active_screen);
}

void UiBridgeController::AttachSink(IUiBridgeSink* sink) {
    m_sink = sink;
    if (!m_enabled || m_sink == nullptr) return;
    m_sink->OnThemeChanged(m_theme);
    m_sink->OnScreenChanged(m_active_screen);
    m_dirty = true;
}

Str UiBridgeController::FormatPlayClock(f64 sim_seconds) {
    const u64 total = static_cast<u64>(std::max(0.0, sim_seconds));
    const u64 hours = total / kSecondsPerHour;
    const u64 minutes = (total % kSecondsPerHour) / kSecondsPerMinute;
    const u64 seconds = total % kSecondsPerMinute;
    return std::format("{:02}:{:02}:{:02}", hours, minutes, seconds);
}

void UiBridgeController::RebuildPartySnapshot(const entt::registry& reg, const RuntimeSessionState& session,
                                              StrView area_name, f64 sim_seconds) {
    m_menu_vm = systems::BuildMenuViewModel(reg, session.roster, &session.inventory);
    EnsureMenuAdapter();
    if (m_menu_ui != nullptr) m_menu_ui->Sync(m_menu_vm);

    if (!area_name.empty()) m_snapshot.area_name.assign(area_name);
    if (sim_seconds > 0.0 || m_snapshot.play_clock.empty()) m_snapshot.play_clock = FormatPlayClock(sim_seconds);
    m_snapshot.currency = session.inventory.currency;
    m_snapshot.party.clear();
    m_snapshot.party.reserve(m_menu_vm.party_cards.size());
    for (usize i = 0u; i < m_menu_vm.party_cards.size(); ++i) {
        const systems::ActorCardView& card = m_menu_vm.party_cards[i];
        m_snapshot.party.push_back(UiBridgePartyRow{
            .name = card.name.empty() ? std::format("Member {}", i + 1u) : card.name,
            .level = static_cast<u32>(std::max<i64>(1, card.level)),
            .hp = card.hp,
            .max_hp = std::max<i64>(1, card.max_hp),
            .ap = card.ap,
            .max_ap = std::max<i64>(1, card.max_ap),
        });
    }
}

void UiBridgeController::SyncFieldMenu(const entt::registry& reg, const RuntimeSessionState& session, StrView area_name,
                                       f64 sim_seconds) {
    if (!m_enabled) return;
    SetActiveScreen(UiScreenKind::FieldHud);
    RebuildPartySnapshot(reg, session, area_name, sim_seconds);
    m_dirty = true;
    (void)FlushIfDirty();
}

void UiBridgeController::SyncDialogue(const DialogueFrame& frame, StrView visible_text, Span<const Str> choices) {
    if (!m_enabled) return;
    SetActiveScreen(UiScreenKind::DialogueOverlay);
    m_snapshot.dialogue.speaker.assign(frame.speaker);
    m_snapshot.dialogue.body.assign(visible_text);
    m_snapshot.dialogue.choices.assign(choices.begin(), choices.end());
    m_dirty = true;
    (void)FlushIfDirty();
}

void UiBridgeController::SyncShop(const ShopRequest& shop, const RuntimeSessionState& session, bool confirm_open) {
    if (!m_enabled) return;
    SetActiveScreen(UiScreenKind::ShopMenu);
    m_snapshot.currency = session.inventory.currency;
    m_snapshot.shop.title = shop.title;
    m_snapshot.shop.confirm_open = confirm_open;
    m_snapshot.shop.item_names.clear();
    m_snapshot.shop.item_prices.clear();
    m_snapshot.shop.item_names.reserve(shop.offers.size());
    m_snapshot.shop.item_prices.reserve(shop.offers.size());
    for (const ShopItemOffer& offer : shop.offers) {
        m_snapshot.shop.item_names.push_back(offer.display_name);
        m_snapshot.shop.item_prices.push_back(offer.base_price);
    }
    m_dirty = true;
    (void)FlushIfDirty();
}

void UiBridgeController::SyncSaveSlots(const RuntimeSessionState& session) {
    if (!m_enabled) return;
    m_snapshot.save_slots.clear();
    m_snapshot.save_slots.reserve(session.save_slots.size());
    for (usize i = 0u; i < session.save_slots.size(); ++i) {
        const SaveSlotRecord& slot = session.save_slots[i];
        m_snapshot.save_slots.push_back(UiBridgeSaveSlotSnapshot{
            .index = static_cast<u32>(i),
            .label = slot.label,
            .area_name = slot.area_id,
            .occupied = slot.occupied,
        });
    }
    m_dirty = true;
    (void)FlushIfDirty();
}

void UiBridgeController::SyncCamp(const entt::registry& reg, const RuntimeSessionState& session, StrView area_name,
                                  f64 sim_seconds) {
    if (!m_enabled) return;
    SetActiveScreen(UiScreenKind::CampMenu);
    RebuildPartySnapshot(reg, session, area_name, sim_seconds);
    m_dirty = true;
    (void)FlushIfDirty();
}

bool UiBridgeController::FlushIfDirty() {
    if (!m_enabled || !m_dirty) return false;
    m_dirty = false;
    ++m_sync_count;
    if (m_sink != nullptr) m_sink->OnSnapshotSynced(m_snapshot);
    return true;
}

} // namespace bof3
