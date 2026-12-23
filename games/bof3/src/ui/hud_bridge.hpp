#pragma once

// Dirty-tracked bridge pushing GameContext, minigames, and notification state across flat C11 openbof::UIServiceTable.
// Strictly engine::client-free so bof3_game can link it directly.

#include <bof3/events.hpp>
#include <bof3/types.hpp>
#include <bof3/world.hpp>
#include <openbof/contract.hpp>

#include <vector>

namespace bof3::ui {

using namespace core;

enum class HudSection : u8 {
    None = 0u,
    Session = 1u << 0u,
    Party = 1u << 1u,
    Battle = 1u << 2u,
    Dialogue = 1u << 3u,
    Shop = 1u << 4u,
    Fishing = 1u << 5u,
    FairyVillage = 1u << 6u,
    Notifications = 1u << 7u,
    All = 0xFFu,
};

inline constexpr f32 kDefaultNoticeTtlSec = 3.0f;

[[nodiscard]] constexpr u32 HudBit(HudSection section) noexcept {
    return static_cast<u32>(section);
}

struct HudPartyRow {
    Str name{};
    u32 level = 1u;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 1;

    bool operator==(const HudPartyRow&) const noexcept = default;
};

struct HudNotice {
    u8 severity = 0u;
    Str title{};
    Str body{};
    f32 ttl_sec = kDefaultNoticeTtlSec;
};

struct HudRumble {
    f32 low_frequency = 0.0f;
    f32 high_frequency = 0.0f;
    u32 duration_ms = 0u;
};

struct HudExtras {
    std::vector<HudPartyRow> party{};
    u32 enemy_count = 0u;
    bool boss_active = false;
    u32 boss_phase = 0u;
    u32 boss_phase_total = 0u;
    Str active_genes{};
    bool dialogue_open = false;
    Str dialogue_speaker{};
    Str dialogue_body{};
    bool shop_open = false;
    Str shop_title{};
    u32 shop_item_count = 0u;
    bool fishing_active = false;
    f32 fishing_tension = 0.0f;
    Str fishing_state{};
    u32 fishing_spot = 0u;
    u32 fairy_count = 0u;
    u32 fairy_food = 0u;
    u32 fairy_expeditions = 0u;
    u32 notification_count = 0u;
};

struct HudSnapshot {
    i64 currency = 0;
    std::vector<HudPartyRow> party{};
    Str area_name{};
    Str hero_name{"Ryu"};
    Str clock_text{"00:00:00"};
    Str active_genes{};
    Str dialogue_speaker{};
    Str dialogue_body{};
    Str shop_title{};
    Str fishing_state{};
    u32 enemy_count = 0u;
    u32 boss_phase = 0u;
    u32 boss_phase_total = 0u;
    u32 shop_item_count = 0u;
    f32 fishing_tension = 0.0f;
    u32 fishing_spot = 0u;
    u32 fairy_count = 0u;
    u32 fairy_food = 0u;
    u32 fairy_expeditions = 0u;
    u32 notification_count = 0u;
    GameMode mode = GameMode::Title;
    bool boss_active = false;
    bool dialogue_open = false;
    bool shop_open = false;
    bool fishing_active = false;
};

class HudBridge {
public:
    HudBridge() = default;

    void MarkAllDirty() noexcept { m_dirty_mask = HudBit(HudSection::All); }
    [[nodiscard]] u32 DirtyMask() const noexcept { return m_dirty_mask; }

    void CaptureContext(const GameContext& ctx, const HudExtras& extras = {});
    void SetFishing(bool active, f32 tension, StrView state_name, u32 spot_index);
    void SetFairyVillage(u32 fairy_count, u32 food_stock, u32 active_expeditions);
    void SetDialogue(bool open, StrView speaker, StrView body);
    void SetShop(bool open, StrView title, u32 item_count);
    void SetBattle(u32 enemy_count, bool boss_active, u32 boss_phase, u32 phase_total, StrView genes);
    void SetNotificationCount(u32 count) noexcept;
    void QueueNotice(u8 severity, StrView title, StrView body, f32 ttl_sec = kDefaultNoticeTtlSec);
    void QueueRumble(f32 low_freq, f32 high_freq, u32 duration_ms);

    // Pushes only dirty sections and queued notices/rumble across flat C11 openbof::UIServiceTable.
    usize Sync(const openbof::HostServiceTable* services);
    usize SyncFromContext(const GameContext& ctx, const openbof::HostServiceTable* services,
                          const HudExtras& extras = {});

    [[nodiscard]] const HudSnapshot& Snapshot() const noexcept { return m_current; }
    [[nodiscard]] StrView ActiveScreen() const noexcept { return m_active_screen; }
    [[nodiscard]] static Str FormatClock(f64 play_seconds);
    [[nodiscard]] static cstr ScreenForMode(GameMode mode) noexcept;

private:
    usize PushScreen(const openbof::UIServiceTable& ui, void* host);
    usize PushSession(const openbof::UIServiceTable& ui, void* host) const;
    usize PushParty(const openbof::UIServiceTable& ui, void* host) const;
    usize PushBattle(const openbof::UIServiceTable& ui, void* host) const;
    usize PushDialogue(const openbof::UIServiceTable& ui, void* host) const;
    usize PushShop(const openbof::UIServiceTable& ui, void* host) const;
    usize PushFishing(const openbof::UIServiceTable& ui, void* host) const;
    usize PushFairyVillage(const openbof::UIServiceTable& ui, void* host) const;
    usize PushNotifications(const openbof::UIServiceTable& ui, void* host) const;
    usize FlushQueues(const openbof::UIServiceTable& ui, void* host);

    HudSnapshot m_current{};
    Str m_active_screen{};
    std::vector<HudNotice> m_pending_notices{};
    std::vector<HudRumble> m_pending_rumbles{};
    u32 m_dirty_mask = HudBit(HudSection::All);
};

} // namespace bof3::ui
