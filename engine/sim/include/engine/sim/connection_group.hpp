#pragma once

#include <engine/sim/event_queue.hpp>

#include <entt/signal/sigh.hpp>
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
    void Add(entt::scoped_connection conn);
    void DisconnectAll() noexcept;
    [[nodiscard]] usize size() const noexcept { return m_event_subscriptions.size() + m_connections.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_event_subscriptions.empty() && m_connections.empty(); }

private:
    std::vector<EventSubscription> m_event_subscriptions;
    std::vector<entt::scoped_connection> m_connections;
};

} // namespace sim
