#include <engine/client/notification_center.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

[[nodiscard]] f32 sanitize_ttl(f32 ttl_sec) noexcept {
    if (!std::isfinite(ttl_sec) || ttl_sec <= 0.0f) {
        return 0.0f;
    }
    return ttl_sec;
}

[[nodiscard]] bool comes_before(const NotificationEntry& a, const NotificationEntry& b) noexcept {
    if (a.priority != b.priority) {
        return a.priority > b.priority;
    }
    return a.id > b.id;
}

void write_entry(NotificationEntry& dst, u64 id, const NotificationRequest& request, f32 ttl,
                 u32 repeat_count) noexcept {
    dst.id = id;
    dst.severity = request.severity;
    dst.group_key = request.group_key;
    dst.priority = request.priority;
    dst.remaining_sec = ttl;
    dst.total_ttl_sec = ttl;
    dst.repeat_count = repeat_count;
    dst.dismissible = request.dismissible;
    dst.title_buf.assign(request.title);
    dst.body_buf.assign(request.body);
}

} // namespace

usize NotificationCenter::find_group_index(StrID group_key) const noexcept {
    if (!group_key) {
        return count_;
    }
    for (usize i = 0u; i < count_; ++i) {
        if (entries_[i].group_key == group_key) {
            return i;
        }
    }
    return count_;
}

void NotificationCenter::sort_active() noexcept {
    std::ranges::sort(entries_.begin(), entries_.begin() + static_cast<isize>(count_), comes_before);
}

u64 NotificationCenter::push(const NotificationRequest& request) noexcept {
    const f32 ttl = sanitize_ttl(request.ttl_sec);
    if (request.group_key) {
        const usize existing = find_group_index(request.group_key);
        if (existing < count_) {
            NotificationEntry& entry = entries_[existing];
            const u64 kept_id = entry.id;
            const u32 repeats = entry.repeat_count == 0xFFFF'FFFFu ? entry.repeat_count : entry.repeat_count + 1u;
            write_entry(entry, kept_id, request, ttl, repeats);
            sort_active();
            return kept_id;
        }
    }

    const u64 id = next_id_++;
    if (count_ < kMaxNotifications) {
        write_entry(entries_[count_], id, request, ttl, 1u);
        ++count_;
        sort_active();
        return id;
    }

    // Active slice is sorted descending by (priority, id), so the tail is lowest priority / oldest.
    const NotificationEntry& tail = entries_[kMaxNotifications - 1u];
    if (request.priority < tail.priority) {
        ++dropped_count_;
        return 0u;
    }
    write_entry(entries_[kMaxNotifications - 1u], id, request, ttl, 1u);
    sort_active();
    return id;
}

usize NotificationCenter::update(f32 dt_seconds) noexcept {
    if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
        return 0u;
    }
    usize removed = 0u;
    usize write_idx = 0u;
    for (usize i = 0u; i < count_; ++i) {
        NotificationEntry& entry = entries_[i];
        // A total_ttl_sec of 0 denotes a sticky notification that persists until dismissed.
        if (entry.total_ttl_sec > 0.0f) {
            entry.remaining_sec -= dt_seconds;
            if (entry.remaining_sec <= 0.0f) {
                ++removed;
                continue;
            }
        }
        if (write_idx != i) {
            entries_[write_idx] = entry;
        }
        ++write_idx;
    }
    count_ = write_idx;
    return removed;
}

bool NotificationCenter::dismiss(u64 id) noexcept {
    if (id == 0u) {
        return false;
    }
    for (usize i = 0u; i < count_; ++i) {
        if (entries_[i].id == id) {
            for (usize j = i + 1u; j < count_; ++j) {
                entries_[j - 1u] = entries_[j];
            }
            --count_;
            return true;
        }
    }
    return false;
}

bool NotificationCenter::dismiss_top_gamepad() noexcept {
    for (usize i = 0u; i < count_; ++i) {
        if (entries_[i].dismissible) {
            return dismiss(entries_[i].id);
        }
    }
    return false;
}

void NotificationCenter::clear() noexcept {
    count_ = 0u;
}

const NotificationEntry* NotificationCenter::find(u64 id) const noexcept {
    if (id == 0u) {
        return nullptr;
    }
    for (usize i = 0u; i < count_; ++i) {
        if (entries_[i].id == id) {
            return &entries_[i];
        }
    }
    return nullptr;
}

} // namespace client
