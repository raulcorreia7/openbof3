#pragma once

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
    void DisconnectAll() noexcept;
    [[nodiscard]] core::usize size() const noexcept { return m_event_subscriptions.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_event_subscriptions.empty(); }

private:
    std::vector<EventSubscription> m_event_subscriptions;
};

} // namespace sim
