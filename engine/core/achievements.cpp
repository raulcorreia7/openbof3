#include <engine/core/achievements.hpp>
#include <engine/core/checked.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace core {

AchievementEntry* AchievementRegistry::FindEntryMutable(StrID id) noexcept {
    for (auto& entry : m_entries) {
        if (entry.def.id == id) return &entry;
    }
    return nullptr;
}

const AchievementEntry* AchievementRegistry::FindEntry(StrID id) const noexcept {
    for (const auto& entry : m_entries) {
        if (entry.def.id == id) return &entry;
    }
    return nullptr;
}

bool AchievementRegistry::Register(const AchievementDef& def) {
    if (def.id.empty() || FindEntry(def.id) != nullptr) return false;
    AchievementDef normalized = def;
    normalized.target_progress = std::max<i64>(1, normalized.target_progress);
    m_entries.push_back(AchievementEntry{.def = normalized, .progress = {}});
    return true;
}

bool AchievementRegistry::Increment(StrID id, i64 delta, u64 tick) {
    if (delta <= 0) return false;
    AchievementEntry* entry = FindEntryMutable(id);
    if (entry == nullptr || entry->progress.unlocked) return false;
    const i64 next = SaturatingAdd<i64>(entry->progress.current, delta);
    entry->progress.current = std::min(next, entry->def.target_progress);
    if (entry->progress.current >= entry->def.target_progress) {
        entry->progress.unlocked = true;
        entry->progress.unlocked_tick = tick;
        m_pending_unlocks.push_back(entry->def.id);
        if (m_notifications_enabled) {
            m_pending_toasts.push_back(entry->def.title.empty() ? std::format("{:016x}", entry->def.id.hash)
                                                                : Str{entry->def.title});
        }
        return true;
    }
    return false;
}

bool AchievementRegistry::Unlock(StrID id, u64 tick) {
    AchievementEntry* entry = FindEntryMutable(id);
    if (entry == nullptr || entry->progress.unlocked) return false;
    entry->progress.current = entry->def.target_progress;
    entry->progress.unlocked = true;
    entry->progress.unlocked_tick = tick;
    m_pending_unlocks.push_back(entry->def.id);
    if (m_notifications_enabled) {
        m_pending_toasts.push_back(entry->def.title.empty() ? std::format("{:016x}", entry->def.id.hash)
                                                            : Str{entry->def.title});
    }
    return true;
}

bool AchievementRegistry::UnlockGuarded(StrView id, bool resimulating, bool synthetic_warp, u64 tick) {
    if (resimulating || synthetic_warp) return false;
    AchievementEntry* entry = FindEntryMutable(StrID{id});
    if (entry == nullptr || entry->progress.unlocked) return false;
    entry->progress.current = entry->def.target_progress;
    entry->progress.unlocked = true;
    entry->progress.unlocked_tick = tick;
    m_pending_unlocks.push_back(entry->def.id);
    if (m_notifications_enabled) {
        m_pending_toasts.emplace_back(id);
    }
    return true;
}

bool AchievementRegistry::IsUnlocked(StrID id) const noexcept {
    const AchievementEntry* entry = FindEntry(id);
    return entry != nullptr && entry->progress.unlocked;
}

Opt<AchievementProgress> AchievementRegistry::Progress(StrID id) const noexcept {
    const AchievementEntry* entry = FindEntry(id);
    if (entry == nullptr) return std::nullopt;
    return entry->progress;
}

const AchievementDef* AchievementRegistry::FindDef(StrID id) const noexcept {
    const AchievementEntry* entry = FindEntry(id);
    return entry != nullptr ? &entry->def : nullptr;
}

usize AchievementRegistry::UnlockedCount() const noexcept {
    usize count = 0u;
    for (const auto& entry : m_entries) {
        if (entry.progress.unlocked) ++count;
    }
    return count;
}

void AchievementRegistry::DrainNewlyUnlocked(std::vector<StrID>& out) {
    out.insert(out.end(), m_pending_unlocks.begin(), m_pending_unlocks.end());
    m_pending_unlocks.clear();
}

void AchievementRegistry::DrainAllToasts(std::vector<Str>& out) {
    out.reserve(out.size() + m_pending_toasts.size());
    for (auto& toast : m_pending_toasts) {
        out.push_back(std::move(toast));
    }
    m_pending_toasts.clear();
}

std::vector<AchievementSnapshotRecord> AchievementRegistry::CaptureState() const {
    std::vector<AchievementSnapshotRecord> out{};
    out.reserve(m_entries.size());
    for (const auto& entry : m_entries) {
        out.push_back(AchievementSnapshotRecord{
            .id_hash = entry.def.id.hash,
            .current = entry.progress.current,
            .unlocked_tick = entry.progress.unlocked_tick,
            .unlocked = entry.progress.unlocked,
        });
    }
    return out;
}

void AchievementRegistry::RestoreState(Span<const AchievementSnapshotRecord> records) noexcept {
    m_pending_unlocks.clear();
    m_pending_toasts.clear();
    for (const auto& rec : records) {
        for (auto& entry : m_entries) {
            if (entry.def.id.hash != rec.id_hash) continue;
            entry.progress.current = std::clamp<i64>(rec.current, 0, entry.def.target_progress);
            entry.progress.unlocked = rec.unlocked || (entry.progress.current >= entry.def.target_progress);
            entry.progress.unlocked_tick = rec.unlocked_tick;
            break;
        }
    }
}

void AchievementRegistry::ResetProgress() noexcept {
    m_pending_unlocks.clear();
    m_pending_toasts.clear();
    for (auto& entry : m_entries) {
        entry.progress = {};
    }
}

} // namespace core
