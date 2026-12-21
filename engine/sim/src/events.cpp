#include <engine/sim/events.hpp>

namespace engine::sim {

bool EventQueue::unsubscribe(SubscriptionId id) noexcept {
    const auto it = std::ranges::lower_bound(owners_, id, {}, &Owner::id);
    if (it == owners_.end() || it->id != id) return false;
    auto* channel = it->channel;
    owners_.erase(it);
    channel->remove(id);
    if (dispatching())
        retired_ = true;
    else
        channel->compact();
    return true;
}

void EventQueue::compact() noexcept {
    retired_ = false;
    const auto count = channels_.size();
    for (usize i = 0; i < count; ++i) channels_.values()[i].second->compact();
}

void EventQueue::flush() {
    require_idle();
    if (!pending_) return;
    DispatchGuard guard{*this};
    const usize count = channels_.size();
    for (auto& [type, channel] : channels_) channel->begin_dispatch();

    pending_ = false;
    try {
        // Handlers can insert new channels and invalidate iterators.
        for (usize i = 0; i < count; ++i) channels_.values()[i].second->deliver();
    } catch (...) {
        pending_ = true;
        throw;
    }
}

void EventQueue::clear() {
    require_idle();
    for (auto& [type, channel] : channels_) channel->clear();
    pending_ = false;
}

void ConnectionGroup::add(EventSubscription conn) {
    event_subscriptions_.push_back(std::move(conn));
}

void ConnectionGroup::add(entt::scoped_connection conn) {
    connections_.push_back(std::move(conn));
}

void ConnectionGroup::disconnect_all() noexcept {
    event_subscriptions_.clear();
    connections_.clear();
}

} // namespace engine::sim
