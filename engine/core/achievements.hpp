#pragma once

// Game-agnostic achievement definition and progress registry with zero host I/O.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace core {

struct AchievementDef {
    StrID id{};
    StrView title{};
    StrView description{};
    i64 target_progress = 1;
    bool hidden = false;
};

struct AchievementProgress {
    i64 current = 0;
    bool unlocked = false;
    u64 unlocked_tick = 0u;
};

struct AchievementEntry {
    AchievementDef def{};
    AchievementProgress progress{};
};

struct AchievementSnapshotRecord {
    u64 id_hash = 0u;
    i64 current = 0;
    u64 unlocked_tick = 0u;
    bool unlocked = false;
};

class AchievementRegistry {
public:
    bool Register(const AchievementDef& def);
    bool Increment(StrID id, i64 delta, u64 tick = 0u);
    bool Unlock(StrID id, u64 tick = 0u);
    bool UnlockGuarded(StrView id, bool resimulating, bool synthetic_warp, u64 tick = 0u);

    void SetNotificationsEnabled(bool enabled) noexcept { m_notifications_enabled = enabled; }
    [[nodiscard]] bool NotificationsEnabled() const noexcept { return m_notifications_enabled; }

    [[nodiscard]] bool IsUnlocked(StrID id) const noexcept;
    [[nodiscard]] Opt<AchievementProgress> Progress(StrID id) const noexcept;
    [[nodiscard]] const AchievementDef* FindDef(StrID id) const noexcept;
    [[nodiscard]] Span<const AchievementEntry> Entries() const noexcept { return m_entries; }
    [[nodiscard]] usize UnlockedCount() const noexcept;
    [[nodiscard]] usize TotalCount() const noexcept { return m_entries.size(); }

    // Drains newly unlocked achievement IDs since the last drain call.
    void DrainNewlyUnlocked(std::vector<StrID>& out);
    [[nodiscard]] bool HasPendingUnlocks() const noexcept { return !m_pending_unlocks.empty(); }

    // Drains transient toast notifications queued since the last drain call.
    void DrainAllToasts(std::vector<Str>& out);
    [[nodiscard]] bool HasPendingToasts() const noexcept { return !m_pending_toasts.empty(); }

    [[nodiscard]] std::vector<AchievementSnapshotRecord> CaptureState() const;
    void RestoreState(Span<const AchievementSnapshotRecord> records) noexcept;
    void ResetProgress() noexcept;

private:
    [[nodiscard]] AchievementEntry* FindEntryMutable(StrID id) noexcept;
    [[nodiscard]] const AchievementEntry* FindEntry(StrID id) const noexcept;

    std::vector<AchievementEntry> m_entries{};
    std::vector<StrID> m_pending_unlocks{};
    std::vector<Str> m_pending_toasts{};
    bool m_notifications_enabled = true;
};

} // namespace core
