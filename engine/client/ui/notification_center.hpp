#pragma once

// Game-agnostic bounded notification queue with typed severities, group deduplication,
// priority preemption, TTL expiry, and gamepad dismiss. Zero steady-state heap allocations.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace client {

using core::f32;
using core::Span;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr usize kMaxNotifications = 16u;
inline constexpr usize kNotificationTitleCap = 64u;
inline constexpr usize kNotificationBodyCap = 160u;
inline constexpr u8 kNotificationUtf8ContMask = 0xC0u;
inline constexpr u8 kNotificationUtf8ContTag = 0x80u;
inline constexpr f32 kDefaultNotificationTtlSec = 4.0f;

enum class NotificationSeverity : u8 {
    Info = 0,
    Success,
    Warning,
    Error,
    Achievement,
    Fallback,
};

// Fixed-capacity inline UTF-8 buffer that avoids splitting multibyte code points on truncation.
template <usize Capacity> struct FixedUTF8 {
    std::array<char, Capacity> bytes{};
    usize length = 0u;

    void Assign(StrView text) noexcept {
        const usize max_len = Capacity > 0u ? Capacity - 1u : 0u;
        usize n = std::min(text.size(), max_len);
        // Back up past any trailing UTF-8 continuation bytes (0b10xxxxxx) if we truncated mid-sequence.
        if (n < text.size() && n > 0u &&
            (static_cast<u8>(text[n]) & kNotificationUtf8ContMask) == kNotificationUtf8ContTag) {
            while (n > 0u && (static_cast<u8>(text[n - 1u]) & kNotificationUtf8ContMask) == kNotificationUtf8ContTag) {
                --n;
            }
            if (n > 0u) --n;
        }
        if (n > 0u) {
            (void)text.copy(bytes.data(), n);
        }
        if constexpr (Capacity > 0u) {
            bytes[n] = '\0';
        }
        length = n;
    }

    [[nodiscard]] StrView View() const noexcept { return StrView{bytes.data(), length}; }
};

struct NotificationRequest {
    NotificationSeverity severity = NotificationSeverity::Info;
    StrID group_key{};
    StrView title{};
    StrView body{};
    f32 ttl_sec = kDefaultNotificationTtlSec;
    u8 priority = 1u;
    bool dismissible = true;
};

struct NotificationEntry {
    u64 id = 0u;
    NotificationSeverity severity = NotificationSeverity::Info;
    StrID group_key{};
    u8 priority = 1u;
    f32 remaining_sec = 0.0f;
    f32 total_ttl_sec = 0.0f;
    u32 repeat_count = 1u;
    bool dismissible = true;
    FixedUTF8<kNotificationTitleCap> title_buf{};
    FixedUTF8<kNotificationBodyCap> body_buf{};

    [[nodiscard]] StrView Title() const noexcept { return title_buf.View(); }
    [[nodiscard]] StrView Body() const noexcept { return body_buf.View(); }
};

class NotificationCenter {
public:
    NotificationCenter() noexcept = default;

    // Pushes or deduplicates a notification. Returns 0 when dropped due to full lower-priority ring.
    [[nodiscard]] u64 Push(const NotificationRequest& request) noexcept;

    // Advances TTL timers and compacts expired entries. Returns number of entries removed.
    usize Update(f32 dt_seconds) noexcept;

    bool Dismiss(u64 id) noexcept;
    // Dismisses the highest-priority dismissible entry (suitable for gamepad cancel/dismiss input).
    bool DismissTopGamepad() noexcept;
    void clear() noexcept;

    [[nodiscard]] usize ActiveCount() const noexcept { return m_count; }
    [[nodiscard]] bool empty() const noexcept { return m_count == 0u; }
    [[nodiscard]] Span<const NotificationEntry> ActiveEntries() const noexcept {
        return Span<const NotificationEntry>{m_entries.data(), m_count};
    }
    [[nodiscard]] const NotificationEntry* find(u64 id) const noexcept;
    [[nodiscard]] u64 DroppedCount() const noexcept { return m_dropped_count; }

private:
    usize FindGroupIndex(StrID group_key) const noexcept;
    void SortActive() noexcept;

    std::array<NotificationEntry, kMaxNotifications> m_entries{};
    usize m_count = 0u;
    u64 m_next_id = 1u;
    u64 m_dropped_count = 0u;
};

} // namespace client
