#include "ui/hud_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace bof3::ui {

namespace {

bool SendText(const openbof::UIServiceTable& ui, void* host, cstr key, StrView value) {
    if (ui.set_value == nullptr) return false;
    const Str owned{value};
    const openbof::UIValue v{static_cast<u8>(openbof::kUIText), false, 0, 0.0, owned.c_str()};
    return ui.set_value(host, key, &v);
}

bool SendInt(const openbof::UIServiceTable& ui, void* host, cstr key, i64 value) {
    if (ui.set_value == nullptr) return false;
    const openbof::UIValue v{static_cast<u8>(openbof::kUIInt), false, value, 0.0, nullptr};
    return ui.set_value(host, key, &v);
}

bool SendBool(const openbof::UIServiceTable& ui, void* host, cstr key, bool value) {
    if (ui.set_value == nullptr) return false;
    const openbof::UIValue v{static_cast<u8>(openbof::kUIBool), value, 0, 0.0, nullptr};
    return ui.set_value(host, key, &v);
}

bool SendFloat(const openbof::UIServiceTable& ui, void* host, cstr key, f64 value) {
    if (ui.set_value == nullptr) return false;
    const openbof::UIValue v{static_cast<u8>(openbof::kUIFloat), false, 0, value, nullptr};
    return ui.set_value(host, key, &v);
}

constexpr u32 kTwoDigitThreshold = 10u;
constexpr f32 kFishingTensionEpsilon = 0.0001f;
constexpr u64 kSecondsPerHour = 3600ULL;
constexpr u64 kSecondsPerMinute = 60ULL;

[[nodiscard]] Str TwoDigit(u32 value) {
    if (value < kTwoDigitThreshold) return "0" + std::to_string(value);
    return std::to_string(value);
}

} // namespace

Str HudBridge::FormatClock(f64 play_seconds) {
    const u64 total = static_cast<u64>(std::max(0.0, std::floor(play_seconds)));
    const u32 hours = static_cast<u32>(total / kSecondsPerHour);
    const u32 minutes = static_cast<u32>((total % kSecondsPerHour) / kSecondsPerMinute);
    const u32 seconds = static_cast<u32>(total % kSecondsPerMinute);
    return TwoDigit(hours) + ":" + TwoDigit(minutes) + ":" + TwoDigit(seconds);
}

cstr HudBridge::ScreenForMode(GameMode mode) noexcept {
    switch (mode) {
    case GameMode::Title:
    case GameMode::StartMenu:
    case GameMode::NameEntry:
    case GameMode::Logo:
    case GameMode::OpeningMovie:
        return "bof3.screen.title";
    case GameMode::Config:
        return "bof3.screen.settings_and_mods";
    case GameMode::Battle:
        return "bof3.screen.battle_hud";
    case GameMode::Dialogue:
        return "bof3.screen.dialogue_overlay";
    case GameMode::Shop:
        return "bof3.screen.shop_menu";
    case GameMode::Menu:
    case GameMode::Camp:
        return "bof3.screen.camp_menu";
    case GameMode::Fishing:
        return "bof3.screen.fishing_hud";
    case GameMode::FairyVillage:
        return "bof3.screen.fairy_village";
    default:
        return "bof3.screen.field_hud";
    }
}

void HudBridge::CaptureContext(const GameContext& ctx, const HudExtras& extras) {
    const Str next_clock = FormatClock(ctx.session.play_seconds);
    if (m_current.mode != ctx.session.mode || m_current.area_name != ctx.session.current_area_id ||
        m_current.hero_name != ctx.session.hero_name || m_current.clock_text != next_clock ||
        m_current.currency != ctx.inventory.currency) {
        m_current.mode = ctx.session.mode;
        m_current.area_name = ctx.session.current_area_id;
        m_current.hero_name = ctx.session.hero_name;
        m_current.clock_text = next_clock;
        m_current.currency = ctx.inventory.currency;
        m_dirty_mask |= HudBit(HudSection::Session);
    }

    if (m_current.party != extras.party) {
        m_current.party = extras.party;
        m_dirty_mask |= HudBit(HudSection::Party);
    }
    SetBattle(extras.enemy_count, extras.boss_active, extras.boss_phase, extras.boss_phase_total, extras.active_genes);
    SetDialogue(extras.dialogue_open, extras.dialogue_speaker, extras.dialogue_body);
    SetShop(extras.shop_open, extras.shop_title, extras.shop_item_count);
    SetFishing(extras.fishing_active, extras.fishing_tension, extras.fishing_state, extras.fishing_spot);
    SetFairyVillage(extras.fairy_count, extras.fairy_food, extras.fairy_expeditions);
    SetNotificationCount(extras.notification_count);
}

void HudBridge::SetFishing(bool active, f32 tension, StrView state_name, u32 spot_index) {
    if (m_current.fishing_active == active && std::abs(m_current.fishing_tension - tension) < kFishingTensionEpsilon &&
        m_current.fishing_state == state_name && m_current.fishing_spot == spot_index) {
        return;
    }
    m_current.fishing_active = active;
    m_current.fishing_tension = std::clamp(tension, 0.0f, 1.0f);
    m_current.fishing_state.assign(state_name);
    m_current.fishing_spot = spot_index;
    m_dirty_mask |= HudBit(HudSection::Fishing);
}

void HudBridge::SetFairyVillage(u32 fairy_count, u32 food_stock, u32 active_expeditions) {
    if (m_current.fairy_count == fairy_count && m_current.fairy_food == food_stock &&
        m_current.fairy_expeditions == active_expeditions) {
        return;
    }
    m_current.fairy_count = fairy_count;
    m_current.fairy_food = food_stock;
    m_current.fairy_expeditions = active_expeditions;
    m_dirty_mask |= HudBit(HudSection::FairyVillage);
}

void HudBridge::SetDialogue(bool open, StrView speaker, StrView body) {
    if (m_current.dialogue_open == open && m_current.dialogue_speaker == speaker && m_current.dialogue_body == body) {
        return;
    }
    m_current.dialogue_open = open;
    m_current.dialogue_speaker.assign(speaker);
    m_current.dialogue_body.assign(body);
    m_dirty_mask |= HudBit(HudSection::Dialogue);
}

void HudBridge::SetShop(bool open, StrView title, u32 item_count) {
    if (m_current.shop_open == open && m_current.shop_title == title && m_current.shop_item_count == item_count) {
        return;
    }
    m_current.shop_open = open;
    m_current.shop_title.assign(title);
    m_current.shop_item_count = item_count;
    m_dirty_mask |= HudBit(HudSection::Shop);
}

void HudBridge::SetBattle(u32 enemy_count, bool boss_active, u32 boss_phase, u32 phase_total, StrView genes) {
    if (m_current.enemy_count == enemy_count && m_current.boss_active == boss_active &&
        m_current.boss_phase == boss_phase && m_current.boss_phase_total == phase_total &&
        m_current.active_genes == genes) {
        return;
    }
    m_current.enemy_count = enemy_count;
    m_current.boss_active = boss_active;
    m_current.boss_phase = boss_phase;
    m_current.boss_phase_total = phase_total;
    m_current.active_genes.assign(genes);
    m_dirty_mask |= HudBit(HudSection::Battle);
}

void HudBridge::SetNotificationCount(u32 count) noexcept {
    if (m_current.notification_count == count) return;
    m_current.notification_count = count;
    m_dirty_mask |= HudBit(HudSection::Notifications);
}

void HudBridge::QueueNotice(u8 severity, StrView title, StrView body, f32 ttl_sec) {
    m_pending_notices.push_back(HudNotice{severity, Str{title}, Str{body}, ttl_sec});
}

void HudBridge::QueueRumble(f32 low_freq, f32 high_freq, u32 duration_ms) {
    m_pending_rumbles.push_back(HudRumble{
        std::clamp(low_freq, 0.0f, 1.0f),
        std::clamp(high_freq, 0.0f, 1.0f),
        duration_ms,
    });
}

usize HudBridge::Sync(const openbof::HostServiceTable* services) {
    if (!openbof::SupportsUI(services) || services->ui == nullptr) return 0u;
    const openbof::UIServiceTable& ui = *services->ui;
    void* host = services->host;
    usize calls = 0u;

    calls += PushScreen(ui, host);
    const auto take = [this](HudSection section) noexcept {
        const u32 bit = HudBit(section);
        if ((m_dirty_mask & bit) == 0u) return false;
        m_dirty_mask &= ~bit;
        return true;
    };

    if (take(HudSection::Session)) calls += PushSession(ui, host);
    if (take(HudSection::Party)) calls += PushParty(ui, host);
    if (take(HudSection::Battle)) calls += PushBattle(ui, host);
    if (take(HudSection::Dialogue)) calls += PushDialogue(ui, host);
    if (take(HudSection::Shop)) calls += PushShop(ui, host);
    if (take(HudSection::Fishing)) calls += PushFishing(ui, host);
    if (take(HudSection::FairyVillage)) calls += PushFairyVillage(ui, host);
    if (take(HudSection::Notifications)) calls += PushNotifications(ui, host);
    calls += FlushQueues(ui, host);
    return calls;
}

usize HudBridge::SyncFromContext(const GameContext& ctx, const openbof::HostServiceTable* services,
                                 const HudExtras& extras) {
    CaptureContext(ctx, extras);
    return Sync(services);
}

usize HudBridge::PushScreen(const openbof::UIServiceTable& ui, void* host) {
    usize calls = 0u;
    const cstr next_cstr = ScreenForMode(m_current.mode);
    const StrView next{next_cstr};
    if (next == m_active_screen) return 0u;
    if (!m_active_screen.empty() && ui.hide_screen != nullptr) {
        if (ui.hide_screen(host, m_active_screen.c_str())) ++calls;
    }
    if (ui.show_screen != nullptr) {
        if (ui.show_screen(host, next_cstr)) ++calls;
    }
    m_active_screen.assign(next);
    return calls;
}

usize HudBridge::PushSession(const openbof::UIServiceTable& ui, void* host) const {
    usize calls = 0u;
    calls += SendText(ui, host, "session.mode", ModeName(m_current.mode)) ? 1u : 0u;
    calls += SendText(ui, host, "field.area_name", m_current.area_name) ? 1u : 0u;
    calls += SendText(ui, host, "party.hero_name", m_current.hero_name) ? 1u : 0u;
    calls += SendText(ui, host, "field.play_clock", m_current.clock_text) ? 1u : 0u;
    calls += SendInt(ui, host, "field.currency", m_current.currency) ? 1u : 0u;
    return calls;
}

usize HudBridge::PushParty(const openbof::UIServiceTable& ui, void* host) const {
    usize calls = 0u;
    calls += SendInt(ui, host, "party.count", static_cast<i64>(m_current.party.size())) ? 1u : 0u;
    for (usize i = 0u; i < m_current.party.size(); ++i) {
        const HudPartyRow& row = m_current.party[i];
        const Str prefix = "party." + std::to_string(i) + ".";
        calls += SendText(ui, host, (prefix + "name").c_str(), row.name) ? 1u : 0u;
        calls += SendInt(ui, host, (prefix + "level").c_str(), static_cast<i64>(row.level)) ? 1u : 0u;
        calls += SendInt(ui, host, (prefix + "hp").c_str(), row.hp) ? 1u : 0u;
        calls += SendInt(ui, host, (prefix + "max_hp").c_str(), row.max_hp) ? 1u : 0u;
        calls += SendInt(ui, host, (prefix + "ap").c_str(), row.ap) ? 1u : 0u;
        calls += SendInt(ui, host, (prefix + "max_ap").c_str(), row.max_ap) ? 1u : 0u;
    }
    return calls;
}

usize HudBridge::PushBattle(const openbof::UIServiceTable& ui, void* host) const {
    usize calls = 0u;
    calls += SendInt(ui, host, "battle.enemies.count", static_cast<i64>(m_current.enemy_count)) ? 1u : 0u;
    calls += SendBool(ui, host, "battle.boss.active", m_current.boss_active) ? 1u : 0u;
    calls += SendInt(ui, host, "battle.boss.phase", static_cast<i64>(m_current.boss_phase)) ? 1u : 0u;
    calls += SendInt(ui, host, "battle.boss.phase_total", static_cast<i64>(m_current.boss_phase_total)) ? 1u : 0u;
    calls += SendText(ui, host, "battle.genes", m_current.active_genes) ? 1u : 0u;
    return calls;
}

usize HudBridge::PushDialogue(const openbof::UIServiceTable& ui, void* host) const {
    usize calls = 0u;
    calls += SendBool(ui, host, "dialogue.open", m_current.dialogue_open) ? 1u : 0u;
    calls += SendText(ui, host, "dialogue.speaker", m_current.dialogue_speaker) ? 1u : 0u;
    calls += SendText(ui, host, "dialogue.body", m_current.dialogue_body) ? 1u : 0u;
    return calls;
}

usize HudBridge::PushShop(const openbof::UIServiceTable& ui, void* host) const {
    usize calls = 0u;
    calls += SendBool(ui, host, "shop.open", m_current.shop_open) ? 1u : 0u;
    calls += SendText(ui, host, "shop.title", m_current.shop_title) ? 1u : 0u;
    calls += SendInt(ui, host, "shop.items.count", static_cast<i64>(m_current.shop_item_count)) ? 1u : 0u;
    return calls;
}

usize HudBridge::PushFishing(const openbof::UIServiceTable& ui, void* host) const {
    usize calls = 0u;
    calls += SendBool(ui, host, "fishing.active", m_current.fishing_active) ? 1u : 0u;
    calls += SendFloat(ui, host, "fishing.tension", static_cast<f64>(m_current.fishing_tension)) ? 1u : 0u;
    calls += SendText(ui, host, "fishing.state", m_current.fishing_state) ? 1u : 0u;
    calls += SendInt(ui, host, "fishing.spot", static_cast<i64>(m_current.fishing_spot)) ? 1u : 0u;
    return calls;
}

usize HudBridge::PushFairyVillage(const openbof::UIServiceTable& ui, void* host) const {
    usize calls = 0u;
    calls += SendInt(ui, host, "fairy.count", static_cast<i64>(m_current.fairy_count)) ? 1u : 0u;
    calls += SendInt(ui, host, "fairy.food", static_cast<i64>(m_current.fairy_food)) ? 1u : 0u;
    calls += SendInt(ui, host, "fairy.expeditions", static_cast<i64>(m_current.fairy_expeditions)) ? 1u : 0u;
    return calls;
}

usize HudBridge::PushNotifications(const openbof::UIServiceTable& ui, void* host) const {
    return SendInt(ui, host, "notifications.count", static_cast<i64>(m_current.notification_count)) ? 1u : 0u;
}

usize HudBridge::FlushQueues(const openbof::UIServiceTable& ui, void* host) {
    usize calls = 0u;
    if (ui.notify != nullptr) {
        for (const auto& note : m_pending_notices) {
            if (ui.notify(host, note.severity, note.title.c_str(), note.body.c_str(), note.ttl_sec)) ++calls;
        }
    }
    m_pending_notices.clear();

    if (ui.rumble != nullptr) {
        for (const auto& pulse : m_pending_rumbles) {
            const openbof::RumblePulse raw{pulse.low_frequency, pulse.high_frequency, pulse.duration_ms};
            if (ui.rumble(host, &raw)) ++calls;
        }
    }
    m_pending_rumbles.clear();
    return calls;
}

} // namespace bof3::ui
