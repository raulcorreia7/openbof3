#pragma once

#include <engine/sim/event_queue.hpp>

#include <entt/signal/sigh.hpp>
#include <vector>

namespace engine::sim {
class ConnectionGroup {
public:
    ConnectionGroup() = default;
    ~ConnectionGroup() = default;

    ConnectionGroup(const ConnectionGroup&) = delete;
    ConnectionGroup& operator=(const ConnectionGroup&) = delete;
    ConnectionGroup(ConnectionGroup&&) noexcept = default;
    ConnectionGroup& operator=(ConnectionGroup&&) noexcept = default;

    void add(EventSubscription conn);
    void add(entt::scoped_connection conn);
    void disconnect_all() noexcept;
    [[nodiscard]] usize size() const noexcept { return event_subscriptions_.size() + connections_.size(); }
    [[nodiscard]] bool empty() const noexcept { return event_subscriptions_.empty() && connections_.empty(); }

private:
    std::vector<EventSubscription> event_subscriptions_;
    std::vector<entt::scoped_connection> connections_;
};

} // namespace engine::sim
