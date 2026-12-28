#pragma once

// Deterministic 7-band UI overlay stack with (owner_pack_id, generation) teardown,
// explicit input blocking focus routing, and owning deduplicated notification queue.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client::ui {

inline constexpr core::usize kOverlayBandCount = 7u;
inline constexpr core::u32 kBuiltinOverlayOwnerPackId = 0u;
inline constexpr core::u64 kBuiltinOverlayGeneration = 0u;
inline constexpr core::u32 kOverlayBandLayerBase = 900u;
inline constexpr core::u32 kOverlayBandLayerStride = 100u;
inline constexpr core::f32 kDefaultNotificationTtlSec = 4.0f;
inline constexpr core::usize kDefaultNotificationQueueCapacity = 32u;

enum class OverlayBand : core::u8 {
    BaseHud = 0u,
    WorldPrompts = 1u,
    Dialogue = 2u,
    Menus = 3u,
    ModWidgets = 4u,
    Toasts = 5u,
    DevTools = 6u,
};

[[nodiscard]] constexpr core::u32 OverlayBandBaseLayer(OverlayBand band) noexcept {
    return kOverlayBandLayerBase + (static_cast<core::u32>(band) * kOverlayBandLayerStride);
}

struct OverlayEntry {
    core::Str id{};
    OverlayBand band = OverlayBand::BaseHud;
    core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId;
    core::u64 generation = kBuiltinOverlayGeneration;
    core::i32 suborder = 0;
    bool visible = true;
    bool blocks_lower_input = false;
    core::u64 sequence = 0u;

    [[nodiscard]] constexpr bool BlocksLowerInput() const noexcept { return visible && blocks_lower_input; }
};

class OverlayStack {
public:
    bool PushOverlay(OverlayEntry entry);
    bool RemoveOverlay(core::StrView id);
    core::usize RemoveByOwner(core::u32 owner_pack_id, core::u64 generation);
    bool SetVisible(core::StrView id, bool visible) noexcept;
    bool SetBlocksLowerInput(core::StrView id, bool blocks) noexcept;
    void Clear() noexcept;

    [[nodiscard]] const OverlayEntry* Find(core::StrView id) const noexcept;
    [[nodiscard]] core::Span<const OverlayEntry> Entries() const noexcept { return m_entries; }
    [[nodiscard]] std::vector<const OverlayEntry*> EntriesInBand(OverlayBand band) const;

    // Focus routing: topmost band with an active blocking overlay absorbs input for all strictly lower bands.
    [[nodiscard]] core::Opt<OverlayBand> TopBlockingBand() const noexcept;
    [[nodiscard]] bool BlocksLowerInput(OverlayBand band) const noexcept;
    [[nodiscard]] bool CanReceiveInput(OverlayBand band) const noexcept;
    [[nodiscard]] bool CanOverlayReceiveInput(core::StrView id) const noexcept;
    [[nodiscard]] const OverlayEntry* FocusedOverlay() const noexcept;

    [[nodiscard]] core::usize Count() const noexcept { return m_entries.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }

private:
    void SortEntries() noexcept;

    std::vector<OverlayEntry> m_entries{};
    core::u64 m_next_sequence = 1u;
};

enum class NotificationCategory : core::u8 {
    System = 0u,
    Gameplay = 1u,
    Achievement = 2u,
    Mod = 3u,
    Network = 4u,
    Dev = 5u,
};

enum class NotificationSeverity : core::u8 {
    Info = 0u,
    Success = 1u,
    Warning = 2u,
    Error = 3u,
};

struct NotificationAction {
    core::StrID action_id{};
    core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId;
    core::u64 generation = kBuiltinOverlayGeneration;

    [[nodiscard]] constexpr bool Valid() const noexcept { return static_cast<bool>(action_id); }

    [[nodiscard]] constexpr bool MatchesGeneration(core::u32 pack_id, core::u64 active_generation) const noexcept {
        return Valid() && owner_pack_id == pack_id && generation == active_generation;
    }
};

struct NotificationArg {
    core::Str key{};
    core::Str value{};

    [[nodiscard]] bool operator==(const NotificationArg&) const noexcept = default;
};

// Fully owning notification value type (zero borrowed StrView fields).
struct Notification {
    core::StrID dedup_key{};
    core::Str dedup_key_text{};
    NotificationCategory category = NotificationCategory::System;
    NotificationSeverity severity = NotificationSeverity::Info;
    core::Str locale_key{};
    std::vector<NotificationArg> args{};
    core::f32 ttl_seconds = kDefaultNotificationTtlSec;
    core::f32 remaining_seconds = kDefaultNotificationTtlSec;
    NotificationAction action{};
    core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId;
    core::u64 generation = kBuiltinOverlayGeneration;
    core::u32 update_count = 1u;
    core::u64 sequence = 0u;
};

class NotificationQueue {
public:
    explicit NotificationQueue(core::usize capacity = kDefaultNotificationQueueCapacity) noexcept;

    core::u64 PushNotification(Notification notification);
    core::usize Tick(core::f32 dt_seconds);
    bool Dismiss(core::u64 sequence);
    core::usize RemoveByOwner(core::u32 owner_pack_id, core::u64 generation);
    void Clear() noexcept;

    [[nodiscard]] const Notification* FindBySequence(core::u64 sequence) const noexcept;
    [[nodiscard]] const Notification* FindByDedupKey(core::StrID dedup_key) const noexcept;
    [[nodiscard]] core::Opt<core::StrID> ResolveAction(core::u64 sequence, core::u32 active_pack_id,
                                                       core::u64 active_generation) const noexcept;

    [[nodiscard]] core::Span<const Notification> Items() const noexcept { return m_items; }
    [[nodiscard]] core::usize Size() const noexcept { return m_items.size(); }
    [[nodiscard]] core::usize Capacity() const noexcept { return m_capacity; }
    [[nodiscard]] bool Empty() const noexcept { return m_items.empty(); }

private:
    [[nodiscard]] core::usize SelectEvictionIndex() const noexcept;

    std::vector<Notification> m_items{};
    core::usize m_capacity = kDefaultNotificationQueueCapacity;
    core::u64 m_next_sequence = 1u;
};

} // namespace client::ui
