#pragma once

// Unbounded reactive ViewModel binding BoF3 field, battle, dialogue, camp, shop, settings,
// mods, Save v2 mod-diff badges, and NotificationCenter into client::IUIBackend.

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui_backend.hpp>

#include <vector>

namespace bof3::ui {

using namespace core;
using core::Str;
using core::StrID;
using core::StrView;

enum class Bof3UITheme : u8 {
    Classic = 0,
    Modern,
};

[[nodiscard]] StrID Bof3ThemeId(Bof3UITheme theme) noexcept;
[[nodiscard]] StrView Bof3ThemeLabel(Bof3UITheme theme) noexcept;
[[nodiscard]] client::UIThemeSpec Bof3ThemeSpec(Bof3UITheme theme) noexcept;

enum class Bof3UIScreen : u8 {
    Title = 0,
    FieldHud,
    BattleHud,
    DialogueOverlay,
    CampMenu,
    ShopMenu,
    SettingsAndMods,
};

[[nodiscard]] StrID Bof3ScreenId(Bof3UIScreen screen) noexcept;

struct PartyMemberView {
    Str name;
    Str portrait_tag;
    u32 level = 1u;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 1;
};

struct EnemyView {
    Str name;
    i64 hp = 0;
    i64 max_hp = 1;
    std::vector<Str> affixes;
};

struct BossPhaseBarView {
    bool active = false;
    Str name;
    u32 phase = 1u;
    u32 phase_total = 1u;
    i64 hp = 0;
    i64 max_hp = 1;
};

struct DragonGeneSlotView {
    Str name;
    i64 ap_cost = 0;
    bool equipped = false;
};

struct DialogueView {
    Str speaker;
    Str body;
    std::vector<Str> choices;
};

struct ShopItemView {
    Str name;
    i64 count = 0;
    i64 price = 0;
};

struct SaveSlotDiffView {
    u32 index = 0u;
    Str label;
    Str area_name;
    u32 mod_diff_count = 0u;
};

struct ModEntryView {
    Str name;
    Str version;
    bool enabled = true;
};

struct SettingsView {
    static constexpr i64 kDefaultMasterVolume = 100;
    Str backend_name;
    Str resolution = "1280x720";
    i64 master_volume = kDefaultMasterVolume;
    bool haptics_enabled = true;
};

enum class DirtyFlag : u16 {
    None = 0u,
    Theme = 1u << 0u,
    Field = 1u << 1u,
    Party = 1u << 2u,
    Battle = 1u << 3u,
    Dialogue = 1u << 4u,
    Shop = 1u << 5u,
    SaveSlots = 1u << 6u,
    Mods = 1u << 7u,
    Settings = 1u << 8u,
    Notifications = 1u << 9u,
    All = 0x03FFu,
};

[[nodiscard]] constexpr u32 DirtyBit(DirtyFlag flag) noexcept {
    return static_cast<u32>(flag);
}

class Bof3UIViewModel {
public:
    Bof3UIViewModel() = default;

    void SetTheme(Bof3UITheme theme) noexcept;
    [[nodiscard]] Bof3UITheme Theme() const noexcept { return m_theme; }

    void SetFieldState(StrView area_name, StrView play_clock, i64 currency);
    void SetParty(std::vector<PartyMemberView> roster);
    void SetEnemies(std::vector<EnemyView> enemies);
    void SetBoss(BossPhaseBarView boss);
    void SetDragonGenes(std::vector<DragonGeneSlotView> genes);
    void SetDialogue(DialogueView dialogue);
    void SetShop(StrView title, std::vector<ShopItemView> items, bool confirm_open);
    void SetSaveSlots(std::vector<SaveSlotDiffView> slots);
    void SetMods(std::vector<ModEntryView> mods);
    void SetSettings(SettingsView settings);
    void SyncNotifications(const client::NotificationCenter& center);

    void MarkAllDirty() noexcept { m_dirty_mask = DirtyBit(DirtyFlag::All); }
    [[nodiscard]] u32 DirtyMask() const noexcept { return m_dirty_mask; }
    [[nodiscard]] bool IsDirty() const noexcept { return m_dirty_mask != 0u; }

    // Pushes only dirty sections into the attached UI backend and clears synced bits.
    usize SyncDirtyTo(client::IUIBackend& backend);

    [[nodiscard]] usize PartyCount() const noexcept { return m_party.size(); }
    [[nodiscard]] usize EnemyCount() const noexcept { return m_enemies.size(); }
    [[nodiscard]] usize DragonGeneCount() const noexcept { return m_dragon_genes.size(); }
    [[nodiscard]] usize NotificationCount() const noexcept { return m_notification_count; }

private:
    usize PushField(client::IUIBackend& backend) const;
    usize PushParty(client::IUIBackend& backend) const;
    usize PushBattle(client::IUIBackend& backend) const;
    usize PushDialogue(client::IUIBackend& backend) const;
    usize PushShop(client::IUIBackend& backend) const;
    usize PushSaves(client::IUIBackend& backend) const;
    usize PushMods(client::IUIBackend& backend) const;
    usize PushSettings(client::IUIBackend& backend) const;

    Bof3UITheme m_theme = Bof3UITheme::Modern;
    Str m_area_name;
    Str m_play_clock = "00:00:00";
    i64 m_currency = 0;
    std::vector<PartyMemberView> m_party;
    std::vector<EnemyView> m_enemies;
    BossPhaseBarView m_boss{};
    std::vector<DragonGeneSlotView> m_dragon_genes;
    DialogueView m_dialogue{};
    Str m_shop_title;
    std::vector<ShopItemView> m_shop_items;
    bool m_shop_confirm_open = false;
    std::vector<SaveSlotDiffView> m_save_slots;
    std::vector<ModEntryView> m_mods;
    SettingsView m_settings{};
    usize m_notification_count = 0u;
    Str m_top_notification_title;
    Str m_top_notification_body;
    u32 m_dirty_mask = DirtyBit(DirtyFlag::All);
};

} // namespace bof3::ui
