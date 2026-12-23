#include <bof3/ui/bof3_ui_viewmodel.hpp>

#include <algorithm>

namespace bof3::ui {

namespace {

using namespace core::literals;

constexpr i64 kPercentScale = 100;
constexpr Vec4 kClassicSurfaceRgba{0.078f, 0.212f, 0.549f, 1.0f};
constexpr Vec4 kClassicAccentRgba{1.0f, 0.902f, 0.502f, 1.0f};
constexpr Vec4 kClassicTextRgba{1.0f, 1.0f, 1.0f, 1.0f};
constexpr Vec4 kModernSurfaceRgba{0.067f, 0.082f, 0.129f, 0.88f};
constexpr Vec4 kModernAccentRgba{0.925f, 0.788f, 0.408f, 1.0f};
constexpr Vec4 kModernTextRgba{0.961f, 0.969f, 0.984f, 1.0f};

[[nodiscard]] i64 SafePercent(i64 value, i64 maximum) noexcept {
    if (maximum <= 0) {
        return 0;
    }
    return std::clamp<i64>((value * kPercentScale) / maximum, 0, kPercentScale);
}

void BindCount(client::IUIBackend& backend, StrView key, usize value, usize& count) {
    backend.BindModel(key, static_cast<i64>(value));
    ++count;
}

void BindStr(client::IUIBackend& backend, StrView key, StrView value, usize& count) {
    backend.BindModel(key, Str{value});
    ++count;
}

void BindInt(client::IUIBackend& backend, StrView key, i64 value, usize& count) {
    backend.BindModel(key, value);
    ++count;
}

void BindBool(client::IUIBackend& backend, StrView key, bool value, usize& count) {
    backend.BindModel(key, value);
    ++count;
}

} // namespace

StrID Bof3ThemeId(Bof3UITheme theme) noexcept {
    return theme == Bof3UITheme::Classic ? "bof3.classic"_id : "bof3.modern"_id;
}

StrView Bof3ThemeLabel(Bof3UITheme theme) noexcept {
    return theme == Bof3UITheme::Classic ? "bof3.classic" : "bof3.modern";
}

client::UIThemeSpec Bof3ThemeSpec(Bof3UITheme theme) noexcept {
    if (theme == Bof3UITheme::Classic) {
        return client::UIThemeSpec{
            .id = Bof3ThemeId(theme),
            .surface_rgba = kClassicSurfaceRgba,
            .accent_rgba = kClassicAccentRgba,
            .text_rgba = kClassicTextRgba,
            .scale = 1.0f,
        };
    }
    return client::UIThemeSpec{
        .id = Bof3ThemeId(theme),
        .surface_rgba = kModernSurfaceRgba,
        .accent_rgba = kModernAccentRgba,
        .text_rgba = kModernTextRgba,
        .scale = 1.0f,
    };
}

StrID Bof3ScreenId(Bof3UIScreen screen) noexcept {
    switch (screen) {
    case Bof3UIScreen::Title:
        return "bof3.screen.title"_id;
    case Bof3UIScreen::FieldHud:
        return "bof3.screen.field_hud"_id;
    case Bof3UIScreen::BattleHud:
        return "bof3.screen.battle_hud"_id;
    case Bof3UIScreen::DialogueOverlay:
        return "bof3.screen.dialogue_overlay"_id;
    case Bof3UIScreen::CampMenu:
        return "bof3.screen.camp_menu"_id;
    case Bof3UIScreen::ShopMenu:
        return "bof3.screen.shop_menu"_id;
    case Bof3UIScreen::SettingsAndMods:
        return "bof3.screen.settings_and_mods"_id;
    }
    return {};
}

void Bof3UIViewModel::SetTheme(Bof3UITheme theme) noexcept {
    if (m_theme == theme) {
        return;
    }
    m_theme = theme;
    m_dirty_mask |= DirtyBit(DirtyFlag::Theme);
}

void Bof3UIViewModel::SetFieldState(StrView area_name, StrView play_clock, i64 currency) {
    m_area_name.assign(area_name);
    m_play_clock.assign(play_clock);
    m_currency = currency;
    m_dirty_mask |= DirtyBit(DirtyFlag::Field);
}

void Bof3UIViewModel::SetParty(std::vector<PartyMemberView> roster) {
    m_party = std::move(roster);
    m_dirty_mask |= DirtyBit(DirtyFlag::Party);
}

void Bof3UIViewModel::SetEnemies(std::vector<EnemyView> enemies) {
    m_enemies = std::move(enemies);
    m_dirty_mask |= DirtyBit(DirtyFlag::Battle);
}

void Bof3UIViewModel::SetBoss(BossPhaseBarView boss) {
    m_boss = std::move(boss);
    m_dirty_mask |= DirtyBit(DirtyFlag::Battle);
}

void Bof3UIViewModel::SetDragonGenes(std::vector<DragonGeneSlotView> genes) {
    m_dragon_genes = std::move(genes);
    m_dirty_mask |= DirtyBit(DirtyFlag::Battle);
}

void Bof3UIViewModel::SetDialogue(DialogueView dialogue) {
    m_dialogue = std::move(dialogue);
    m_dirty_mask |= DirtyBit(DirtyFlag::Dialogue);
}

void Bof3UIViewModel::SetShop(StrView title, std::vector<ShopItemView> items, bool confirm_open) {
    m_shop_title.assign(title);
    m_shop_items = std::move(items);
    m_shop_confirm_open = confirm_open;
    m_dirty_mask |= DirtyBit(DirtyFlag::Shop);
}

void Bof3UIViewModel::SetSaveSlots(std::vector<SaveSlotDiffView> slots) {
    m_save_slots = std::move(slots);
    m_dirty_mask |= DirtyBit(DirtyFlag::SaveSlots);
}

void Bof3UIViewModel::SetMods(std::vector<ModEntryView> mods) {
    m_mods = std::move(mods);
    m_dirty_mask |= DirtyBit(DirtyFlag::Mods);
}

void Bof3UIViewModel::SetSettings(SettingsView settings) {
    m_settings = std::move(settings);
    m_dirty_mask |= DirtyBit(DirtyFlag::Settings);
}

void Bof3UIViewModel::SyncNotifications(const client::NotificationCenter& center) {
    const usize next_count = center.ActiveCount();
    StrView next_title{};
    StrView next_body{};
    if (!center.empty()) {
        const client::NotificationEntry& top = center.ActiveEntries()[0];
        next_title = top.Title();
        next_body = top.Body();
    }
    if (next_count == m_notification_count && next_title == m_top_notification_title &&
        next_body == m_top_notification_body) {
        return;
    }
    m_notification_count = next_count;
    m_top_notification_title.assign(next_title);
    m_top_notification_body.assign(next_body);
    m_dirty_mask |= DirtyBit(DirtyFlag::Notifications);
}

usize Bof3UIViewModel::PushField(client::IUIBackend& backend) const {
    usize n = 0u;
    BindStr(backend, "field.area_name", m_area_name, n);
    BindStr(backend, "field.play_clock", m_play_clock, n);
    BindInt(backend, "field.currency", m_currency, n);
    return n;
}

usize Bof3UIViewModel::PushParty(client::IUIBackend& backend) const {
    usize n = 0u;
    BindCount(backend, "party.count", m_party.size(), n);
    if (!m_party.empty()) {
        const PartyMemberView& lead = m_party[0];
        BindStr(backend, "party.lead.name", lead.name, n);
        BindInt(backend, "party.lead.hp_percent", SafePercent(lead.hp, lead.max_hp), n);
    }
    return n;
}

usize Bof3UIViewModel::PushBattle(client::IUIBackend& backend) const {
    usize n = 0u;
    BindCount(backend, "battle.enemies.count", m_enemies.size(), n);
    BindBool(backend, "battle.boss.active", m_boss.active, n);
    BindStr(backend, "battle.boss.name", m_boss.name, n);
    BindInt(backend, "battle.boss.phase", static_cast<i64>(m_boss.phase), n);
    BindInt(backend, "battle.boss.phase_total", static_cast<i64>(m_boss.phase_total), n);
    BindInt(backend, "battle.boss.hp_percent", SafePercent(m_boss.hp, m_boss.max_hp), n);
    BindCount(backend, "battle.dragon_genes.count", m_dragon_genes.size(), n);
    return n;
}

usize Bof3UIViewModel::PushDialogue(client::IUIBackend& backend) const {
    usize n = 0u;
    BindStr(backend, "dialogue.speaker", m_dialogue.speaker, n);
    BindStr(backend, "dialogue.body", m_dialogue.body, n);
    BindCount(backend, "dialogue.choices.count", m_dialogue.choices.size(), n);
    return n;
}

usize Bof3UIViewModel::PushShop(client::IUIBackend& backend) const {
    usize n = 0u;
    BindStr(backend, "shop.title", m_shop_title, n);
    BindCount(backend, "shop.items.count", m_shop_items.size(), n);
    BindBool(backend, "shop.confirm_open", m_shop_confirm_open, n);
    return n;
}

usize Bof3UIViewModel::PushSaves(client::IUIBackend& backend) const {
    usize n = 0u;
    u32 diff_total = 0u;
    for (const SaveSlotDiffView& slot : m_save_slots) {
        diff_total += slot.mod_diff_count;
    }
    BindCount(backend, "save_slots.count", m_save_slots.size(), n);
    BindInt(backend, "save_slots.mod_diff_total", static_cast<i64>(diff_total), n);
    return n;
}

usize Bof3UIViewModel::PushMods(client::IUIBackend& backend) const {
    usize n = 0u;
    BindCount(backend, "mods.count", m_mods.size(), n);
    return n;
}

usize Bof3UIViewModel::PushSettings(client::IUIBackend& backend) const {
    usize n = 0u;
    BindStr(backend, "settings.backend_name", m_settings.backend_name, n);
    BindStr(backend, "settings.resolution", m_settings.resolution, n);
    BindInt(backend, "settings.master_volume", m_settings.master_volume, n);
    BindBool(backend, "settings.haptics_enabled", m_settings.haptics_enabled, n);
    return n;
}

usize Bof3UIViewModel::SyncDirtyTo(client::IUIBackend& backend) {
    if (m_dirty_mask == 0u) {
        return 0u;
    }
    usize synced = 0u;
    const auto take = [this](DirtyFlag flag) noexcept {
        const u32 bit = DirtyBit(flag);
        if ((m_dirty_mask & bit) == 0u) {
            return false;
        }
        m_dirty_mask &= ~bit;
        return true;
    };
    if (take(DirtyFlag::Theme)) {
        backend.SetTheme(Bof3ThemeSpec(m_theme));
        BindStr(backend, "theme.id", Bof3ThemeLabel(m_theme), synced);
        BindStr(backend, "theme.label", Bof3ThemeLabel(m_theme), synced);
    }
    if (take(DirtyFlag::Field)) synced += PushField(backend);
    if (take(DirtyFlag::Party)) synced += PushParty(backend);
    if (take(DirtyFlag::Battle)) synced += PushBattle(backend);
    if (take(DirtyFlag::Dialogue)) synced += PushDialogue(backend);
    if (take(DirtyFlag::Shop)) synced += PushShop(backend);
    if (take(DirtyFlag::SaveSlots)) synced += PushSaves(backend);
    if (take(DirtyFlag::Mods)) synced += PushMods(backend);
    if (take(DirtyFlag::Settings)) synced += PushSettings(backend);
    if (take(DirtyFlag::Notifications)) {
        BindCount(backend, "notifications.count", m_notification_count, synced);
        BindStr(backend, "notifications.top_title", m_top_notification_title, synced);
        BindStr(backend, "notifications.top_body", m_top_notification_body, synced);
    }
    return synced;
}

} // namespace bof3::ui
