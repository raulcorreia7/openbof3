#include <bof3/ui/bof3_ui_viewmodel.hpp>

#include <algorithm>

namespace bof3::ui {

namespace {

using namespace core::literals;

[[nodiscard]] i64 safe_percent(i64 value, i64 maximum) noexcept {
    if (maximum <= 0) {
        return 0;
    }
    return std::clamp<i64>((value * 100) / maximum, 0, 100);
}

void bind_count(client::IUIBackend& backend, StrView key, usize value, usize& count) {
    backend.bind_model(key, static_cast<i64>(value));
    ++count;
}

void bind_str(client::IUIBackend& backend, StrView key, StrView value, usize& count) {
    backend.bind_model(key, Str{value});
    ++count;
}

void bind_int(client::IUIBackend& backend, StrView key, i64 value, usize& count) {
    backend.bind_model(key, value);
    ++count;
}

void bind_bool(client::IUIBackend& backend, StrView key, bool value, usize& count) {
    backend.bind_model(key, value);
    ++count;
}

} // namespace

StrID bof3_theme_id(Bof3UITheme theme) noexcept {
    return theme == Bof3UITheme::Classic ? "bof3.classic"_id : "bof3.modern"_id;
}

StrView bof3_theme_label(Bof3UITheme theme) noexcept {
    return theme == Bof3UITheme::Classic ? "bof3.classic" : "bof3.modern";
}

client::UIThemeSpec bof3_theme_spec(Bof3UITheme theme) noexcept {
    if (theme == Bof3UITheme::Classic) {
        return client::UIThemeSpec{
            .id = bof3_theme_id(theme),
            .surface_rgba = Vec4{0.078f, 0.212f, 0.549f, 1.0f},
            .accent_rgba = Vec4{1.0f, 0.902f, 0.502f, 1.0f},
            .text_rgba = Vec4{1.0f, 1.0f, 1.0f, 1.0f},
            .scale = 1.0f,
        };
    }
    return client::UIThemeSpec{
        .id = bof3_theme_id(theme),
        .surface_rgba = Vec4{0.067f, 0.082f, 0.129f, 0.88f},
        .accent_rgba = Vec4{0.925f, 0.788f, 0.408f, 1.0f},
        .text_rgba = Vec4{0.961f, 0.969f, 0.984f, 1.0f},
        .scale = 1.0f,
    };
}

StrID bof3_screen_id(Bof3UIScreen screen) noexcept {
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

void Bof3UIViewModel::set_theme(Bof3UITheme theme) noexcept {
    if (theme_ == theme) {
        return;
    }
    theme_ = theme;
    dirty_mask_ |= dirty_bit(DirtyFlag::Theme);
}

void Bof3UIViewModel::set_field_state(StrView area_name, StrView play_clock, i64 currency) {
    area_name_.assign(area_name);
    play_clock_.assign(play_clock);
    currency_ = currency;
    dirty_mask_ |= dirty_bit(DirtyFlag::Field);
}

void Bof3UIViewModel::set_party(std::vector<PartyMemberView> roster) {
    party_ = std::move(roster);
    dirty_mask_ |= dirty_bit(DirtyFlag::Party);
}

void Bof3UIViewModel::set_enemies(std::vector<EnemyView> enemies) {
    enemies_ = std::move(enemies);
    dirty_mask_ |= dirty_bit(DirtyFlag::Battle);
}

void Bof3UIViewModel::set_boss(BossPhaseBarView boss) {
    boss_ = std::move(boss);
    dirty_mask_ |= dirty_bit(DirtyFlag::Battle);
}

void Bof3UIViewModel::set_dragon_genes(std::vector<DragonGeneSlotView> genes) {
    dragon_genes_ = std::move(genes);
    dirty_mask_ |= dirty_bit(DirtyFlag::Battle);
}

void Bof3UIViewModel::set_dialogue(DialogueView dialogue) {
    dialogue_ = std::move(dialogue);
    dirty_mask_ |= dirty_bit(DirtyFlag::Dialogue);
}

void Bof3UIViewModel::set_shop(StrView title, std::vector<ShopItemView> items, bool confirm_open) {
    shop_title_.assign(title);
    shop_items_ = std::move(items);
    shop_confirm_open_ = confirm_open;
    dirty_mask_ |= dirty_bit(DirtyFlag::Shop);
}

void Bof3UIViewModel::set_save_slots(std::vector<SaveSlotDiffView> slots) {
    save_slots_ = std::move(slots);
    dirty_mask_ |= dirty_bit(DirtyFlag::SaveSlots);
}

void Bof3UIViewModel::set_mods(std::vector<ModEntryView> mods) {
    mods_ = std::move(mods);
    dirty_mask_ |= dirty_bit(DirtyFlag::Mods);
}

void Bof3UIViewModel::set_settings(SettingsView settings) {
    settings_ = std::move(settings);
    dirty_mask_ |= dirty_bit(DirtyFlag::Settings);
}

void Bof3UIViewModel::sync_notifications(const client::NotificationCenter& center) {
    const usize next_count = center.active_count();
    StrView next_title{};
    StrView next_body{};
    if (!center.empty()) {
        const client::NotificationEntry& top = center.active_entries()[0];
        next_title = top.title();
        next_body = top.body();
    }
    if (next_count == notification_count_ && next_title == top_notification_title_ &&
        next_body == top_notification_body_) {
        return;
    }
    notification_count_ = next_count;
    top_notification_title_.assign(next_title);
    top_notification_body_.assign(next_body);
    dirty_mask_ |= dirty_bit(DirtyFlag::Notifications);
}

usize Bof3UIViewModel::push_field(client::IUIBackend& backend) const {
    usize n = 0u;
    bind_str(backend, "field.area_name", area_name_, n);
    bind_str(backend, "field.play_clock", play_clock_, n);
    bind_int(backend, "field.currency", currency_, n);
    return n;
}

usize Bof3UIViewModel::push_party(client::IUIBackend& backend) const {
    usize n = 0u;
    bind_count(backend, "party.count", party_.size(), n);
    if (!party_.empty()) {
        const PartyMemberView& lead = party_[0];
        bind_str(backend, "party.lead.name", lead.name, n);
        bind_int(backend, "party.lead.hp_percent", safe_percent(lead.hp, lead.max_hp), n);
    }
    return n;
}

usize Bof3UIViewModel::push_battle(client::IUIBackend& backend) const {
    usize n = 0u;
    bind_count(backend, "battle.enemies.count", enemies_.size(), n);
    bind_bool(backend, "battle.boss.active", boss_.active, n);
    bind_str(backend, "battle.boss.name", boss_.name, n);
    bind_int(backend, "battle.boss.phase", static_cast<i64>(boss_.phase), n);
    bind_int(backend, "battle.boss.phase_total", static_cast<i64>(boss_.phase_total), n);
    bind_int(backend, "battle.boss.hp_percent", safe_percent(boss_.hp, boss_.max_hp), n);
    bind_count(backend, "battle.dragon_genes.count", dragon_genes_.size(), n);
    return n;
}

usize Bof3UIViewModel::push_dialogue(client::IUIBackend& backend) const {
    usize n = 0u;
    bind_str(backend, "dialogue.speaker", dialogue_.speaker, n);
    bind_str(backend, "dialogue.body", dialogue_.body, n);
    bind_count(backend, "dialogue.choices.count", dialogue_.choices.size(), n);
    return n;
}

usize Bof3UIViewModel::push_shop(client::IUIBackend& backend) const {
    usize n = 0u;
    bind_str(backend, "shop.title", shop_title_, n);
    bind_count(backend, "shop.items.count", shop_items_.size(), n);
    bind_bool(backend, "shop.confirm_open", shop_confirm_open_, n);
    return n;
}

usize Bof3UIViewModel::push_saves(client::IUIBackend& backend) const {
    usize n = 0u;
    u32 diff_total = 0u;
    for (const SaveSlotDiffView& slot : save_slots_) {
        diff_total += slot.mod_diff_count;
    }
    bind_count(backend, "save_slots.count", save_slots_.size(), n);
    bind_int(backend, "save_slots.mod_diff_total", static_cast<i64>(diff_total), n);
    return n;
}

usize Bof3UIViewModel::push_mods(client::IUIBackend& backend) const {
    usize n = 0u;
    bind_count(backend, "mods.count", mods_.size(), n);
    return n;
}

usize Bof3UIViewModel::push_settings(client::IUIBackend& backend) const {
    usize n = 0u;
    bind_str(backend, "settings.backend_name", settings_.backend_name, n);
    bind_str(backend, "settings.resolution", settings_.resolution, n);
    bind_int(backend, "settings.master_volume", settings_.master_volume, n);
    bind_bool(backend, "settings.haptics_enabled", settings_.haptics_enabled, n);
    return n;
}

usize Bof3UIViewModel::sync_dirty_to(client::IUIBackend& backend) {
    if (dirty_mask_ == 0u) {
        return 0u;
    }
    usize synced = 0u;
    const auto take = [this](DirtyFlag flag) noexcept {
        const u32 bit = dirty_bit(flag);
        if ((dirty_mask_ & bit) == 0u) {
            return false;
        }
        dirty_mask_ &= ~bit;
        return true;
    };
    if (take(DirtyFlag::Theme)) {
        backend.set_theme(bof3_theme_spec(theme_));
        bind_str(backend, "theme.id", bof3_theme_label(theme_), synced);
        bind_str(backend, "theme.label", bof3_theme_label(theme_), synced);
    }
    if (take(DirtyFlag::Field)) synced += push_field(backend);
    if (take(DirtyFlag::Party)) synced += push_party(backend);
    if (take(DirtyFlag::Battle)) synced += push_battle(backend);
    if (take(DirtyFlag::Dialogue)) synced += push_dialogue(backend);
    if (take(DirtyFlag::Shop)) synced += push_shop(backend);
    if (take(DirtyFlag::SaveSlots)) synced += push_saves(backend);
    if (take(DirtyFlag::Mods)) synced += push_mods(backend);
    if (take(DirtyFlag::Settings)) synced += push_settings(backend);
    if (take(DirtyFlag::Notifications)) {
        bind_count(backend, "notifications.count", notification_count_, synced);
        bind_str(backend, "notifications.top_title", top_notification_title_, synced);
        bind_str(backend, "notifications.top_body", top_notification_body_, synced);
    }
    return synced;
}

} // namespace bof3::ui
