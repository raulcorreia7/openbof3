#pragma once

#include <engine/sim/entity_store.hpp>
#include <engine/sim/event_queue.hpp>

#include <vector>

namespace sim {
class ConnectionGroup {
public:
    ConnectionGroup() = default;
    ~ConnectionGroup() = default;

    ConnectionGroup(const ConnectionGroup&) = delete;
    ConnectionGroup& operator=(const ConnectionGroup&) = delete;
    ConnectionGroup(ConnectionGroup&&) noexcept = default;
    ConnectionGroup& operator=(ConnectionGroup&&) noexcept = default;

    void Add(EventSubscription conn);
    void Add(ScopedSignal conn);
    void DisconnectAll() noexcept;
    [[nodiscard]] usize size() const noexcept { return m_event_subscriptions.size() + m_connections.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_event_subscriptions.empty() && m_connections.empty(); }

private:
    std::vector<EventSubscription> m_event_subscriptions;
    std::vector<ScopedSignal> m_connections;
};

} // namespace sim
