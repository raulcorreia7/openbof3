#pragma once

// Game-agnostic bounded notification queue with typed severities, group deduplication,
// priority preemption, TTL expiry, and gamepad dismiss. Zero steady-state heap allocations.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace client {

using namespace core;
using core::StrID;
using core::StrView;

inline constexpr usize kMaxNotifications = 16u;
inline constexpr usize kNotificationTitleCap = 64u;
inline constexpr usize kNotificationBodyCap = 160u;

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

    void assign(StrView text) noexcept {
        const usize max_len = Capacity > 0u ? Capacity - 1u : 0u;
        usize n = std::min(text.size(), max_len);
        // Back up past any trailing UTF-8 continuation bytes (0b10xxxxxx) if we truncated mid-sequence.
        if (n < text.size() && n > 0u && (static_cast<u8>(text[n]) & 0xC0u) == 0x80u) {
            while (n > 0u && (static_cast<u8>(text[n - 1u]) & 0xC0u) == 0x80u) {
                --n;
            }
            if (n > 0u) --n;
        }
        if (n > 0u) {
            std::memcpy(bytes.data(), text.data(), n);
        }
        if constexpr (Capacity > 0u) {
            bytes[n] = '\0';
        }
        length = n;
    }

    [[nodiscard]] StrView view() const noexcept { return StrView{bytes.data(), length}; }
};

struct NotificationRequest {
    NotificationSeverity severity = NotificationSeverity::Info;
    StrID group_key{};
    StrView title{};
    StrView body{};
    f32 ttl_sec = 4.0f;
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

    [[nodiscard]] StrView title() const noexcept { return title_buf.view(); }
    [[nodiscard]] StrView body() const noexcept { return body_buf.view(); }
};

class NotificationCenter {
public:
    NotificationCenter() noexcept = default;

    // Pushes or deduplicates a notification. Returns 0 when dropped due to full lower-priority ring.
    [[nodiscard]] u64 push(const NotificationRequest& request) noexcept;

    // Advances TTL timers and compacts expired entries. Returns number of entries removed.
    usize update(f32 dt_seconds) noexcept;

    bool dismiss(u64 id) noexcept;
    // Dismisses the highest-priority dismissible entry (suitable for gamepad cancel/dismiss input).
    bool dismiss_top_gamepad() noexcept;
    void clear() noexcept;

    [[nodiscard]] usize active_count() const noexcept { return count_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0u; }
    [[nodiscard]] Span<const NotificationEntry> active_entries() const noexcept {
        return Span<const NotificationEntry>{entries_.data(), count_};
    }
    [[nodiscard]] const NotificationEntry* find(u64 id) const noexcept;
    [[nodiscard]] u64 dropped_count() const noexcept { return dropped_count_; }

private:
    usize find_group_index(StrID group_key) const noexcept;
    void sort_active() noexcept;

    std::array<NotificationEntry, kMaxNotifications> entries_{};
    usize count_ = 0u;
    u64 next_id_ = 1u;
    u64 dropped_count_ = 0u;
};

} // namespace client
