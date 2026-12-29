#include <engine/sim/event_bus.hpp>

namespace sim {

bool EventQueue::Unsubscribe(SubscriptionID id) noexcept {
    const auto it = std::ranges::lower_bound(m_owners, id, {}, &Owner::id);
    if (it == m_owners.end() || it->id != id) return false;
    auto* channel = it->channel;
    m_owners.erase(it);
    channel->Remove(id);
    if (Dispatching())
        m_retired = true;
    else
        channel->Compact();
    return true;
}

void EventQueue::Compact() noexcept {
    m_retired = false;
    const auto count = m_channels.size();
    for (usize i = 0; i < count; ++i) m_channels.values()[i].second->Compact();
}

void EventQueue::Flush() {
    RequireIdle();
    if (!m_pending) return;
    auto guard = EnterDispatch();
    constexpr usize kInlineDirtyChannels = 8u;
    core::SmallVector<IChannel*, kInlineDirtyChannels> active = std::move(m_dirty_channels);
    m_dirty_channels.clear();
    for (IChannel* ch : active) {
        ch->queued_dirty = false;
        ch->BeginDispatch();
    }
    m_pending = false;
    usize idx = 0u;
    try {
        for (; idx < active.size(); ++idx) active[idx]->Deliver();
    } catch (...) {
        for (usize rem = idx; rem < active.size(); ++rem) {
            if (!active[rem]->queued_dirty) {
                active[rem]->queued_dirty = true;
                m_dirty_channels.push_back(active[rem]);
            }
        }
        m_pending = true;
        throw;
    }
}

void EventQueue::clear() {
    RequireIdle();
    for (auto& [type, channel] : m_channels) channel->clear();
    m_dirty_channels.clear();
    m_pending = false;
}

void ConnectionGroup::Add(EventSubscription conn) {
    m_event_subscriptions.push_back(std::move(conn));
}

void ConnectionGroup::DisconnectAll() noexcept {
    m_event_subscriptions.clear();
}

} // namespace sim
