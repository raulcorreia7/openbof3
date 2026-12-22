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

[[nodiscard]] StrID bof3_theme_id(Bof3UITheme theme) noexcept;
[[nodiscard]] StrView bof3_theme_label(Bof3UITheme theme) noexcept;
[[nodiscard]] client::UIThemeSpec bof3_theme_spec(Bof3UITheme theme) noexcept;

enum class Bof3UIScreen : u8 {
    Title = 0,
    FieldHud,
    BattleHud,
    DialogueOverlay,
    CampMenu,
    ShopMenu,
    SettingsAndMods,
};

[[nodiscard]] StrID bof3_screen_id(Bof3UIScreen screen) noexcept;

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
    Str backend_name;
    Str resolution = "1280x720";
    i64 master_volume = 100;
    bool haptics_enabled = true;
};

enum class DirtyFlag : u32 {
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

[[nodiscard]] constexpr u32 dirty_bit(DirtyFlag flag) noexcept {
    return static_cast<u32>(flag);
}

class Bof3UIViewModel {
public:
    Bof3UIViewModel() = default;

    void set_theme(Bof3UITheme theme) noexcept;
    [[nodiscard]] Bof3UITheme theme() const noexcept { return theme_; }

    void set_field_state(StrView area_name, StrView play_clock, i64 currency);
    void set_party(std::vector<PartyMemberView> roster);
    void set_enemies(std::vector<EnemyView> enemies);
    void set_boss(BossPhaseBarView boss);
    void set_dragon_genes(std::vector<DragonGeneSlotView> genes);
    void set_dialogue(DialogueView dialogue);
    void set_shop(StrView title, std::vector<ShopItemView> items, bool confirm_open);
    void set_save_slots(std::vector<SaveSlotDiffView> slots);
    void set_mods(std::vector<ModEntryView> mods);
    void set_settings(SettingsView settings);
    void sync_notifications(const client::NotificationCenter& center);

    void mark_all_dirty() noexcept { dirty_mask_ = dirty_bit(DirtyFlag::All); }
    [[nodiscard]] u32 dirty_mask() const noexcept { return dirty_mask_; }
    [[nodiscard]] bool is_dirty() const noexcept { return dirty_mask_ != 0u; }

    // Pushes only dirty sections into the attached UI backend and clears synced bits.
    usize sync_dirty_to(client::IUIBackend& backend);

    [[nodiscard]] usize party_count() const noexcept { return party_.size(); }
    [[nodiscard]] usize enemy_count() const noexcept { return enemies_.size(); }
    [[nodiscard]] usize dragon_gene_count() const noexcept { return dragon_genes_.size(); }
    [[nodiscard]] usize notification_count() const noexcept { return notification_count_; }

private:
    usize push_field(client::IUIBackend& backend) const;
    usize push_party(client::IUIBackend& backend) const;
    usize push_battle(client::IUIBackend& backend) const;
    usize push_dialogue(client::IUIBackend& backend) const;
    usize push_shop(client::IUIBackend& backend) const;
    usize push_saves(client::IUIBackend& backend) const;
    usize push_mods(client::IUIBackend& backend) const;
    usize push_settings(client::IUIBackend& backend) const;

    Bof3UITheme theme_ = Bof3UITheme::Modern;
    Str area_name_;
    Str play_clock_ = "00:00:00";
    i64 currency_ = 0;
    std::vector<PartyMemberView> party_;
    std::vector<EnemyView> enemies_;
    BossPhaseBarView boss_{};
    std::vector<DragonGeneSlotView> dragon_genes_;
    DialogueView dialogue_{};
    Str shop_title_;
    std::vector<ShopItemView> shop_items_;
    bool shop_confirm_open_ = false;
    std::vector<SaveSlotDiffView> save_slots_;
    std::vector<ModEntryView> mods_;
    SettingsView settings_{};
    usize notification_count_ = 0u;
    Str top_notification_title_;
    Str top_notification_body_;
    u32 dirty_mask_ = dirty_bit(DirtyFlag::All);
};

} // namespace bof3::ui
