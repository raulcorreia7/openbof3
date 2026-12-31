#include <engine/client/ui/overlay_stack.hpp>
#include <engine/sim/rewind.hpp>

#include <algorithm>
#include <ranges>
#include <tuple>
#include <utility>

namespace client::ui {

namespace internal {

[[nodiscard]] bool OverlayOrderLess(const OverlayEntry& lhs, const OverlayEntry& rhs) noexcept {
    return std::tuple{static_cast<core::u8>(lhs.band), lhs.suborder, lhs.sequence, core::StrView{lhs.id}} <
           std::tuple{static_cast<core::u8>(rhs.band), rhs.suborder, rhs.sequence, core::StrView{rhs.id}};
}

[[nodiscard]] bool DedupMatches(const Notification& existing, const Notification& incoming) noexcept {
    if (!incoming.dedup_key || existing.dedup_key != incoming.dedup_key) return false;
    if (!existing.dedup_key_text.empty() && !incoming.dedup_key_text.empty()) {
        return existing.dedup_key_text == incoming.dedup_key_text;
    }
    return true;
}

} // namespace internal

void OverlayStack::SortEntries() noexcept {
    std::ranges::sort(m_entries, internal::OverlayOrderLess);
}

bool OverlayStack::PushOverlay(OverlayEntry entry) {
    if (entry.id.empty()) return false;
    entry.sequence = m_next_sequence++;
    const auto existing = std::ranges::find(m_entries, entry.id, &OverlayEntry::id);
    if (existing != m_entries.end()) {
        *existing = std::move(entry);
    } else {
        m_entries.push_back(std::move(entry));
    }
    SortEntries();
    return true;
}

bool OverlayStack::RemoveOverlay(core::StrView id) {
    const auto erased = std::erase_if(m_entries, [id](const OverlayEntry& e) noexcept { return e.id == id; });
    return erased > 0u;
}

core::usize OverlayStack::RemoveByOwner(core::u32 owner_pack_id, core::u64 generation) {
    return std::erase_if(m_entries, [owner_pack_id, generation](const OverlayEntry& e) noexcept {
        return e.owner_pack_id == owner_pack_id && e.generation == generation;
    });
}

bool OverlayStack::SetVisible(core::StrView id, bool visible) noexcept {
    const auto it = std::ranges::find(m_entries, id, &OverlayEntry::id);
    if (it == m_entries.end()) return false;
    it->visible = visible;
    return true;
}

bool OverlayStack::SetBlocksLowerInput(core::StrView id, bool blocks) noexcept {
    const auto it = std::ranges::find(m_entries, id, &OverlayEntry::id);
    if (it == m_entries.end()) return false;
    it->blocks_lower_input = blocks;
    return true;
}

void OverlayStack::Clear() noexcept {
    m_entries.clear();
    m_next_sequence = 1u;
}

const OverlayEntry* OverlayStack::Find(core::StrView id) const noexcept {
    const auto it = std::ranges::find(m_entries, id, &OverlayEntry::id);
    return it == m_entries.end() ? nullptr : &*it;
}

std::vector<const OverlayEntry*> OverlayStack::EntriesInBand(OverlayBand band) const {
    std::vector<const OverlayEntry*> out{};
    for (const OverlayEntry& entry : m_entries) {
        if (entry.band == band) out.push_back(&entry);
    }
    return out;
}

core::Opt<OverlayBand> OverlayStack::TopBlockingBand() const noexcept {
    for (const OverlayEntry& entry : std::views::reverse(m_entries)) {
        if (entry.BlocksLowerInput()) return entry.band;
    }
    return std::nullopt;
}

bool OverlayStack::BlocksLowerInput(OverlayBand band) const noexcept {
    return std::ranges::any_of(m_entries, [band](const OverlayEntry& entry) noexcept {
        return entry.band == band && entry.BlocksLowerInput();
    });
}

bool OverlayStack::CanReceiveInput(OverlayBand band) const noexcept {
    const core::Opt<OverlayBand> blocking = TopBlockingBand();
    if (!blocking.has_value()) return true;
    return static_cast<core::u8>(band) >= static_cast<core::u8>(*blocking);
}

bool OverlayStack::CanOverlayReceiveInput(core::StrView id) const noexcept {
    const OverlayEntry* entry = Find(id);
    if (entry == nullptr || !entry->visible) return false;
    return CanReceiveInput(entry->band);
}

const OverlayEntry* OverlayStack::FocusedOverlay() const noexcept {
    for (const OverlayEntry& entry : std::views::reverse(m_entries)) {
        if (entry.BlocksLowerInput()) return &entry;
    }
    for (const OverlayEntry& entry : std::views::reverse(m_entries)) {
        if (entry.visible) return &entry;
    }
    return nullptr;
}

NotificationQueue::NotificationQueue(core::usize capacity) noexcept
    : m_capacity(std::max<core::usize>(core::usize{1u}, capacity)) {}

core::usize NotificationQueue::SelectEvictionIndex() const noexcept {
    core::usize best = 0u;
    for (core::usize i = 1u; i < m_items.size(); ++i) {
        const auto cur_sev = static_cast<core::u8>(m_items[i].severity);
        const auto best_sev = static_cast<core::u8>(m_items[best].severity);
        if (cur_sev < best_sev || (cur_sev == best_sev && m_items[i].sequence < m_items[best].sequence)) {
            best = i;
        }
    }
    return best;
}

core::u64 NotificationQueue::PushNotification(Notification notification) {
    if (sim::IsResimulating()) return 0u;
    if (!notification.dedup_key && !notification.dedup_key_text.empty()) {
        notification.dedup_key = core::StrID{notification.dedup_key_text};
    }
    notification.ttl_seconds = std::max(0.0f, notification.ttl_seconds);
    notification.remaining_seconds = notification.ttl_seconds;

    if (notification.dedup_key) {
        for (Notification& existing : m_items) {
            if (!internal::DedupMatches(existing, notification)) continue;
            const core::u32 next_updates = existing.update_count + 1u;
            const core::u64 seq = m_next_sequence++;
            existing = std::move(notification);
            existing.update_count = next_updates;
            existing.sequence = seq;
            return seq;
        }
    }

    if (m_items.size() >= m_capacity) {
        const core::usize evict_idx = SelectEvictionIndex();
        m_items.erase(m_items.begin() + static_cast<core::isize>(evict_idx));
    }

    notification.update_count = 1u;
    notification.sequence = m_next_sequence++;
    const core::u64 seq = notification.sequence;
    m_items.push_back(std::move(notification));
    return seq;
}

core::usize NotificationQueue::Tick(core::f32 dt_seconds) {
    const core::f32 step = std::max(0.0f, dt_seconds);
    for (Notification& item : m_items) {
        item.remaining_seconds -= step;
    }
    return std::erase_if(m_items, [](const Notification& item) noexcept { return item.remaining_seconds <= 0.0f; });
}

bool NotificationQueue::Dismiss(core::u64 sequence) {
    return std::erase_if(m_items, [sequence](const Notification& item) noexcept { return item.sequence == sequence; }) >
           0u;
}

core::usize NotificationQueue::RemoveByOwner(core::u32 owner_pack_id, core::u64 generation) {
    return std::erase_if(m_items, [owner_pack_id, generation](const Notification& item) noexcept {
        return item.owner_pack_id == owner_pack_id && item.generation == generation;
    });
}

void NotificationQueue::Clear() noexcept {
    m_items.clear();
    m_next_sequence = 1u;
}

const Notification* NotificationQueue::FindBySequence(core::u64 sequence) const noexcept {
    const auto it = std::ranges::find(m_items, sequence, &Notification::sequence);
    return it == m_items.end() ? nullptr : &*it;
}

const Notification* NotificationQueue::FindByDedupKey(core::StrID dedup_key) const noexcept {
    if (!dedup_key) return nullptr;
    const auto it = std::ranges::find(m_items, dedup_key, &Notification::dedup_key);
    return it == m_items.end() ? nullptr : &*it;
}

core::Opt<core::StrID> NotificationQueue::ResolveAction(core::u64 sequence, core::u32 active_pack_id,
                                                        core::u64 active_generation) const noexcept {
    const Notification* item = FindBySequence(sequence);
    if (item == nullptr || !item->action.MatchesGeneration(active_pack_id, active_generation)) {
        return std::nullopt;
    }
    return item->action.action_id;
}

} // namespace client::ui
