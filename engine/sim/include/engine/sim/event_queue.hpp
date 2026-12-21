#pragma once

#include <engine/core/types.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <entt/core/type_info.hpp>
#include <functional>
#include <memory>
#include <stdexcept>
#include <typeindex>
#include <utility>
#include <vector>

namespace engine::sim {

using namespace engine::types;

class EventBus;
class EventSubscription;

// One simulation thread owns the queue. Each barrier delivers events in channel order,
// FIFO within a channel. Events enqueued by a handler wait for the next barrier.
class EventQueue {
public:
    using SubscriptionId = u64;
    static constexpr SubscriptionId kInvalidSubscription = 0;

    EventQueue() = default;
    ~EventQueue() noexcept { *lifetime_ = nullptr; }
    EventQueue(const EventQueue&) = delete;
    EventQueue& operator=(const EventQueue&) = delete;

    template <class Event> SubscriptionId subscribe(std::function<void(const Event&)> fn) {
        return attach<Event>(std::move(fn), {});
    }

    bool unsubscribe(SubscriptionId id) noexcept;
    [[nodiscard]] bool is_subscribed(SubscriptionId id) const noexcept {
        return std::ranges::binary_search(owners_, id, {}, &Owner::id);
    }
    [[nodiscard]] usize subscription_count() const noexcept { return owners_.size(); }
    [[nodiscard]] bool dispatching() const noexcept { return depth_ != 0; }

    template <class Event> void reserve(usize capacity) {
        require_idle();
        auto& ch = channel<Event>();
        ch.pending.reserve(capacity);
        ch.ready.reserve(capacity);
    }

    template <class Event> void enqueue(Event event) { emplace<Event>(std::move(event)); }

    template <class Event, class... Args> void trigger(Args&&... args) {
        if (auto* ch = find_channel<Event>()) {
            DispatchGuard guard{*this};
            ch->invoke(Event(std::forward<Args>(args)...));
        }
    }

    template <class Event> void flush_type() {
        require_idle();
        if (auto* ch = find_channel<Event>()) {
            DispatchGuard guard{*this};
            ch->begin_dispatch();
            ch->deliver();
        }
    }

    // A throwing handler consumes its event. Subsequent events remain queued.
    void flush();
    void clear();

private:
    struct DispatchGuard {
        EventQueue& queue;
        explicit DispatchGuard(EventQueue& owner) noexcept : queue(owner) { ++queue.depth_; }
        ~DispatchGuard() {
            if (--queue.depth_ == 0 && queue.retired_) queue.compact();
        }
        DispatchGuard(const DispatchGuard&) = delete;
        DispatchGuard& operator=(const DispatchGuard&) = delete;
    };

    struct Key {
        const void* candidate{};
        const void* instance{};
        bool operator==(const Key&) const = default;
    };

    struct IChannel {
        virtual ~IChannel() = default;
        virtual void begin_dispatch() = 0;
        virtual void deliver() = 0;
        virtual void clear() = 0;
        virtual void remove(SubscriptionId id) noexcept = 0;
        virtual void compact() noexcept = 0;
    };

    template <class Event> struct Channel final : IChannel {
        struct Slot {
            SubscriptionId id;
            Key key;
            std::function<void(const Event&)> fn;
        };

        std::vector<Event> pending;
        std::vector<Event> ready;
        std::vector<std::unique_ptr<Slot>> slots;

        void remove(SubscriptionId id) noexcept override {
            const auto it = std::ranges::find(slots, id, &Slot::id);
            if (it == slots.end()) return;
            (*it)->id = kInvalidSubscription;
        }

        void compact() noexcept override {
            // Destroy the callable outside vector mutation. Its captures can own other subscriptions.
            while (true) {
                const auto it = std::ranges::find(slots, kInvalidSubscription, &Slot::id);
                if (it == slots.end()) return;
                auto removed = std::move(*it);
                slots.erase(it);
            }
        }

        void invoke(const Event& event) {
            const usize count = slots.size();
            for (usize i = 0; i < count; ++i) {
                const auto& slot = *slots[i];
                if (slot.id) slot.fn(event);
            }
        }

        void begin_dispatch() override {
            if (ready.empty()) {
                ready.swap(pending);
            } else {
                // Earlier channels may have thrown before this channel was visited.
                for (auto& ev : pending) ready.emplace_back(std::move(ev));
                pending.clear();
            }
        }

        void deliver() override {
            usize consumed = 0;
            try {
                while (consumed < ready.size()) invoke(ready[consumed++]);
            } catch (...) {
                ready.erase(ready.begin(), ready.begin() + static_cast<isize>(consumed));
                throw;
            }
            ready.clear();
        }

        void clear() override {
            pending.clear();
            ready.clear();
        }
    };

    void require_idle() const {
        if (dispatching()) throw std::logic_error("Cannot change an event barrier during dispatch");
    }

    template <class Event, class... Args> void emplace(Args&&... args) {
        channel<Event>().pending.emplace_back(std::forward<Args>(args)...);
        pending_ = true;
    }

    struct Owner {
        SubscriptionId id;
        IChannel* channel;
    };
    struct Lookup {
        const std::type_info* type{};
        IChannel* channel{};
    };

    // Channels are stable for the queue's lifetime. Colliding types fall back to the full index.
    template <class Event> Lookup& lookup() noexcept {
        return recent_[entt::type_hash<Event>::value() % recent_.size()];
    }

    template <class Event> Channel<Event>* find_channel() noexcept {
        auto& entry = lookup<Event>();
        if (entry.type != &typeid(Event)) {
            const auto it = channels_.find(typeid(Event));
            entry = {&typeid(Event), it == channels_.end() ? nullptr : it->second.get()};
        }
        return static_cast<Channel<Event>*>(entry.channel);
    }

    template <class Event> Channel<Event>& channel() {
        if (auto* data = find_channel<Event>()) return *data;
        auto created = std::make_unique<Channel<Event>>();
        auto& data = *created;
        channels_.emplace(typeid(Event), std::move(created));
        lookup<Event>() = {&typeid(Event), &data};
        return data;
    }

    template <class Event> SubscriptionId attach(std::function<void(const Event&)> fn, Key key) {
        if (!fn || !next_id_) return kInvalidSubscription;
        auto& ch = channel<Event>();
        if (key.candidate) disconnect<Event>(key);
        const auto id = next_id_++;
        auto slot = std::make_unique<typename Channel<Event>::Slot>(id, key, std::move(fn));
        ch.slots.push_back(std::move(slot));
        try {
            owners_.push_back({id, &ch});
        } catch (...) {
            ch.slots.pop_back();
            throw;
        }
        return id;
    }

    template <class Event> void disconnect(Key key) {
        if (auto* ch = find_channel<Event>()) {
            for (const auto& slot : ch->slots) {
                if (slot->id && slot->key == key) {
                    unsubscribe(slot->id);
                    return;
                }
            }
        }
    }

    // Dense storage preserves insertion order because channels live until the queue is destroyed.
    ankerl::unordered_dense::map<std::type_index, std::unique_ptr<IChannel>> channels_;
    std::array<Lookup, 8> recent_{};
    // Monotonic IDs keep the lookup table sorted without work during publication.
    std::vector<Owner> owners_;
    std::shared_ptr<EventQueue*> lifetime_ = std::make_shared<EventQueue*>(this);
    SubscriptionId next_id_ = 1;
    void compact() noexcept;
    u32 depth_{};
    bool retired_{};
    bool pending_{};

    friend class EventBus;
    friend class EventSubscription;
};

class EventSubscription {
public:
    EventSubscription() noexcept = default;
    ~EventSubscription() { reset(); }
    EventSubscription(const EventSubscription&) = delete;
    EventSubscription& operator=(const EventSubscription&) = delete;

    EventSubscription(EventSubscription&& other) noexcept = default;
    EventSubscription& operator=(EventSubscription&& other) noexcept {
        if (this != &other) {
            reset();
            owner_ = std::move(other.owner_);
            id_ = other.id_;
        }
        return *this;
    }

    void reset() noexcept {
        if (auto owner = owner_.lock(); owner && *owner) (*owner)->unsubscribe(id_);
        owner_.reset();
    }

    [[nodiscard]] bool active() const noexcept {
        auto owner = owner_.lock();
        return owner && *owner && (*owner)->is_subscribed(id_);
    }

private:
    friend class EventBus;
    EventSubscription(EventQueue& queue, EventQueue::SubscriptionId id) noexcept : owner_(queue.lifetime_), id_(id) {}

    std::weak_ptr<EventQueue*> owner_;
    EventQueue::SubscriptionId id_{};
};

} // namespace engine::sim
