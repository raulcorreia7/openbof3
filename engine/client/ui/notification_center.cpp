#include <engine/client/notification_center.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

[[nodiscard]] f32 SanitizeTtl(f32 ttl_sec) noexcept {
    if (!std::isfinite(ttl_sec) || ttl_sec <= 0.0f) {
        return 0.0f;
    }
    return ttl_sec;
}

[[nodiscard]] bool ComesBefore(const NotificationEntry& a, const NotificationEntry& b) noexcept {
    if (a.priority != b.priority) {
        return a.priority > b.priority;
    }
    return a.id > b.id;
}

void WriteEntry(NotificationEntry& dst, u64 id, const NotificationRequest& request, f32 ttl,
                u32 repeat_count) noexcept {
    dst.id = id;
    dst.severity = request.severity;
    dst.group_key = request.group_key;
    dst.priority = request.priority;
    dst.remaining_sec = ttl;
    dst.total_ttl_sec = ttl;
    dst.repeat_count = repeat_count;
    dst.dismissible = request.dismissible;
    dst.title_buf.Assign(request.title);
    dst.body_buf.Assign(request.body);
}

} // namespace

usize NotificationCenter::FindGroupIndex(StrID group_key) const noexcept {
    if (!group_key) {
        return m_count;
    }
    for (usize i = 0u; i < m_count; ++i) {
        if (m_entries[i].group_key == group_key) {
            return i;
        }
    }
    return m_count;
}

void NotificationCenter::SortActive() noexcept {
    std::ranges::sort(m_entries.begin(), m_entries.begin() + static_cast<isize>(m_count), ComesBefore);
}

u64 NotificationCenter::Push(const NotificationRequest& request) noexcept {
    const f32 ttl = SanitizeTtl(request.ttl_sec);
    if (request.group_key) {
        const usize existing = FindGroupIndex(request.group_key);
        if (existing < m_count) {
            NotificationEntry& entry = m_entries[existing];
            const u64 kept_id = entry.id;
            const u32 repeats = entry.repeat_count == 0xFFFF'FFFFu ? entry.repeat_count : entry.repeat_count + 1u;
            WriteEntry(entry, kept_id, request, ttl, repeats);
            SortActive();
            return kept_id;
        }
    }

    const u64 id = m_next_id++;
    if (m_count < kMaxNotifications) {
        WriteEntry(m_entries[m_count], id, request, ttl, 1u);
        ++m_count;
        SortActive();
        return id;
    }

    // Active slice is sorted descending by (priority, id), so the tail is lowest priority / oldest.
    const NotificationEntry& tail = m_entries[kMaxNotifications - 1u];
    if (request.priority < tail.priority) {
        ++m_dropped_count;
        return 0u;
    }
    WriteEntry(m_entries[kMaxNotifications - 1u], id, request, ttl, 1u);
    SortActive();
    return id;
}

usize NotificationCenter::Update(f32 dt_seconds) noexcept {
    if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
        return 0u;
    }
    usize removed = 0u;
    usize write_idx = 0u;
    for (usize i = 0u; i < m_count; ++i) {
        NotificationEntry& entry = m_entries[i];
        // A total_ttl_sec of 0 denotes a sticky notification that persists until dismissed.
        if (entry.total_ttl_sec > 0.0f) {
            entry.remaining_sec -= dt_seconds;
            if (entry.remaining_sec <= 0.0f) {
                ++removed;
                continue;
            }
        }
        if (write_idx != i) {
            m_entries[write_idx] = entry;
        }
        ++write_idx;
    }
    m_count = write_idx;
    return removed;
}

bool NotificationCenter::Dismiss(u64 id) noexcept {
    if (id == 0u) {
        return false;
    }
    for (usize i = 0u; i < m_count; ++i) {
        if (m_entries[i].id == id) {
            for (usize j = i + 1u; j < m_count; ++j) {
                m_entries[j - 1u] = m_entries[j];
            }
            --m_count;
            return true;
        }
    }
    return false;
}

bool NotificationCenter::DismissTopGamepad() noexcept {
    for (usize i = 0u; i < m_count; ++i) {
        if (m_entries[i].dismissible) {
            return Dismiss(m_entries[i].id);
        }
    }
    return false;
}

void NotificationCenter::clear() noexcept {
    m_count = 0u;
}

const NotificationEntry* NotificationCenter::find(u64 id) const noexcept {
    if (id == 0u) {
        return nullptr;
    }
    for (usize i = 0u; i < m_count; ++i) {
        if (m_entries[i].id == id) {
            return &m_entries[i];
        }
    }
    return nullptr;
}

} // namespace client
