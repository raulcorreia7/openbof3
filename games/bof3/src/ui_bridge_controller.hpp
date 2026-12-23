#pragma once

// Pay-only-for-what-you-use bridge syncing MenusAndWorldController state into
// ClassicMenuUI/ModernMenuUI and an optional host IUiBridgeSink (e.g. Bof3UISystem).
// Kept free of engine::client headers so bof3_slice and game.so remain isolated.

#include <bof3/dialogue.hpp>
#include <bof3/systems/ui_contracts.hpp>

#include "runtime_state.hpp"

#include <memory>
#include <vector>

namespace bof3 {

enum class UiThemeMode : u8 {
    Classic = 0,
    Modern,
};

[[nodiscard]] constexpr StrView UiThemeModeName(UiThemeMode theme) noexcept {
    return theme == UiThemeMode::Classic ? systems::kClassicStyleName : systems::kModernStyleName;
}

enum class UiScreenKind : u8 {
    Title = 0,
    FieldHud,
    BattleHud,
    DialogueOverlay,
    CampMenu,
    ShopMenu,
    SettingsAndMods,
};

struct UiBridgePartyRow {
    Str name;
    u32 level = 1u;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 1;
};

struct UiBridgeDialogueSnapshot {
    Str speaker;
    Str body;
    std::vector<Str> choices;
};

struct UiBridgeShopSnapshot {
    Str title;
    std::vector<Str> item_names;
    std::vector<i64> item_prices;
    bool confirm_open = false;
};

struct UiBridgeSaveSlotSnapshot {
    u32 index = 0u;
    Str label;
    Str area_name;
    bool occupied = false;
};

struct UiBridgeStateSnapshot {
    UiThemeMode theme = UiThemeMode::Classic;
    UiScreenKind active_screen = UiScreenKind::FieldHud;
    Str area_name;
    Str play_clock = "00:00:00";
    i64 currency = 0;
    std::vector<UiBridgePartyRow> party;
    UiBridgeDialogueSnapshot dialogue{};
    UiBridgeShopSnapshot shop{};
    std::vector<UiBridgeSaveSlotSnapshot> save_slots;
};

// Optional host/client adapter forwarding snapshots into bof3::ui::Bof3UISystem and Bof3UIViewModel.
class IUiBridgeSink {
public:
    virtual ~IUiBridgeSink() = default;
    virtual void OnThemeChanged(UiThemeMode theme) = 0;
    virtual void OnScreenChanged(UiScreenKind screen) = 0;
    virtual void OnSnapshotSynced(const UiBridgeStateSnapshot& snapshot) = 0;
};

class UiBridgeController {
public:
    void Reset() noexcept;

    void SetEnabled(bool enabled);
    [[nodiscard]] bool IsEnabled() const noexcept { return m_enabled; }

    void SetTheme(UiThemeMode theme);
    [[nodiscard]] UiThemeMode Theme() const noexcept { return m_theme; }

    void SetActiveScreen(UiScreenKind screen);
    [[nodiscard]] UiScreenKind ActiveScreen() const noexcept { return m_active_screen; }

    void AttachSink(IUiBridgeSink* sink);

    void SyncFieldMenu(const entt::registry& reg, const RuntimeSessionState& session, StrView area_name = {},
                       f64 sim_seconds = 0.0);
    void SyncDialogue(const DialogueFrame& frame, StrView visible_text, Span<const Str> choices);
    void SyncShop(const ShopRequest& shop, const RuntimeSessionState& session, bool confirm_open);
    void SyncSaveSlots(const RuntimeSessionState& session);
    void SyncCamp(const entt::registry& reg, const RuntimeSessionState& session, StrView area_name = {},
                  f64 sim_seconds = 0.0);

    bool FlushIfDirty();

    [[nodiscard]] const systems::IGameUI* MenuUi() const noexcept { return m_menu_ui.get(); }
    [[nodiscard]] const systems::MenuViewModel& MenuViewModel() const noexcept { return m_menu_vm; }
    [[nodiscard]] const UiBridgeStateSnapshot& Snapshot() const noexcept { return m_snapshot; }
    [[nodiscard]] u64 SyncCount() const noexcept { return m_sync_count; }
    [[nodiscard]] bool IsDirty() const noexcept { return m_dirty; }

private:
    void EnsureMenuAdapter();
    void RebuildPartySnapshot(const entt::registry& reg, const RuntimeSessionState& session, StrView area_name,
                              f64 sim_seconds);
    [[nodiscard]] static Str FormatPlayClock(f64 sim_seconds);

    std::unique_ptr<systems::IGameUI> m_menu_ui;
    systems::MenuViewModel m_menu_vm{};
    UiBridgeStateSnapshot m_snapshot{};
    IUiBridgeSink* m_sink = nullptr;
    UiThemeMode m_theme = UiThemeMode::Classic;
    UiScreenKind m_active_screen = UiScreenKind::FieldHud;
    u64 m_sync_count = 0u;
    bool m_enabled = false;
    bool m_dirty = false;
};

} // namespace bof3
