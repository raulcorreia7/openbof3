#include <engine/sim/events.hpp>

namespace engine::sim {

void EventQueue::flush() {
    // 1. Swap all double-buffered channels BEFORE invoking any handlers.
    const usize count = channel_order_.size();
    for (usize i = 0; i < count; ++i) {
        channel_order_[i]->swap_buffers();
    }

    // 2. Dispatch read buffers; any re-entrant enqueue() writes to write_buf for the next flush().
    for (usize i = 0; i < count; ++i) {
        channel_order_[i]->dispatch_read_buffer();
    }

    // 3. Flush entt::dispatcher deferred events.
    dispatcher_.update();
}

void EventQueue::clear() {
    for (IChannel* ch : channel_order_) {
        ch->clear();
    }
    dispatcher_.clear();
}

void ConnectionGroup::add(entt::scoped_connection conn) {
    connections_.push_back(std::move(conn));
}

void ConnectionGroup::disconnect_all() noexcept {
    connections_.clear();
}

} // namespace engine::sim
