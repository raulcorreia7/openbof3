#include <engine/sim/events.hpp>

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
    const usize count = m_channels.size();
    for (auto& [type, channel] : m_channels) channel->BeginDispatch();

    m_pending = false;
    try {
        // Handlers can insert new channels and invalidate iterators.
        for (usize i = 0; i < count; ++i) m_channels.values()[i].second->Deliver();
    } catch (...) {
        m_pending = true;
        throw;
    }
}

void EventQueue::clear() {
    RequireIdle();
    for (auto& [type, channel] : m_channels) channel->clear();
    m_pending = false;
}

void ConnectionGroup::Add(EventSubscription conn) {
    m_event_subscriptions.push_back(std::move(conn));
}

void ConnectionGroup::Add(entt::scoped_connection conn) {
    m_connections.push_back(std::move(conn));
}

void ConnectionGroup::DisconnectAll() noexcept {
    m_event_subscriptions.clear();
    m_connections.clear();
}

} // namespace sim
