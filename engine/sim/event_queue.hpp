#pragma once

#include <engine/core/memory/small_vector.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/scalars.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <stdexcept>
#include <typeindex>
#include <utility>
#include <vector>

namespace sim {

using core::isize;
using core::u32;
using core::u64;
using core::usize;

class EventBus;
class EventSubscription;

// One simulation thread owns the queue. Each barrier delivers events in channel order,
// FIFO within a channel. Events enqueued by a handler wait for the next barrier.
class EventQueue {
public:
    using SubscriptionID = u64;
    static constexpr SubscriptionID kInvalidSubscription = 0;

    EventQueue() = default;
    ~EventQueue() noexcept {
        if (m_lifetime) *m_lifetime = nullptr;
    }
    EventQueue(const EventQueue&) = delete;
    EventQueue& operator=(const EventQueue&) = delete;

    template <class Event> SubscriptionID Subscribe(std::function<void(const Event&)> fn) {
        return Attach<Event>(std::move(fn), {});
    }

    bool Unsubscribe(SubscriptionID id) noexcept;
    [[nodiscard]] bool IsSubscribed(SubscriptionID id) const noexcept {
        return std::ranges::binary_search(m_owners, id, {}, &Owner::id);
    }
    [[nodiscard]] usize SubscriptionCount() const noexcept { return m_owners.size(); }
    [[nodiscard]] bool Dispatching() const noexcept { return m_depth != 0; }

    template <class Event> void reserve(usize capacity) {
        RequireIdle();
        auto& ch = GetChannel<Event>();
        ch.pending.reserve(capacity);
        ch.ready.reserve(capacity);
    }

    template <class Event> void Enqueue(Event event) { emplace<Event>(std::move(event)); }

    template <class Event, class... Args> void Trigger(Args&&... args) {
        if (auto* ch = FindChannel<Event>()) {
            ++m_depth;
            auto guard = core::raii::MakeScopeExit([this] {
                if (--m_depth == 0 && m_retired) Compact();
            });
            ch->Invoke(Event(std::forward<Args>(args)...));
        }
    }

    template <class Event> void FlushType() {
        RequireIdle();
        if (auto* ch = FindChannel<Event>()) {
            ++m_depth;
            auto guard = core::raii::MakeScopeExit([this] {
                if (--m_depth == 0 && m_retired) Compact();
            });
            ch->BeginDispatch();
            ch->Deliver();
        }
    }

    // A throwing handler consumes its event. Subsequent events remain queued.
    void Flush();
    void clear();

private:
    auto EnterDispatch() noexcept {
        ++m_depth;
        return core::raii::MakeScopeExit([this] {
            if (--m_depth == 0 && m_retired) Compact();
        });
    }

    struct Key {
        const void* candidate{};
        const void* instance{};
        bool operator==(const Key&) const = default;
    };

    struct IChannel {
        bool queued_dirty = false;
        virtual ~IChannel() = default;
        virtual void BeginDispatch() = 0;
        virtual void Deliver() = 0;
        virtual void clear() = 0;
        virtual void Remove(SubscriptionID id) noexcept = 0;
        virtual void Compact() noexcept = 0;
    };

    template <class Event> struct Channel final : IChannel {
        struct Slot {
            SubscriptionID id;
            Key key;
            std::function<void(const Event&)> fn;
        };

        std::vector<Event> pending;
        std::vector<Event> ready;
        std::deque<Slot> slots;

        void Remove(SubscriptionID id) noexcept override {
            const auto it = std::ranges::find(slots, id, &Slot::id);
            if (it == slots.end()) return;
            it->id = kInvalidSubscription;
        }

        void Compact() noexcept override {
            // Destroy the callable outside deque mutation. Its captures can own other subscriptions.
            while (true) {
                const auto it = std::ranges::find(slots, kInvalidSubscription, &Slot::id);
                if (it == slots.end()) return;
                auto removed_fn = std::move(it->fn);
                slots.erase(it);
            }
        }

        void Invoke(const Event& event) {
            const usize count = slots.size();
            for (usize i = 0; i < count; ++i) {
                const auto& slot = slots[i];
                if (slot.id) slot.fn(event);
            }
        }

        void BeginDispatch() override {
            if (ready.empty()) {
                ready.swap(pending);
            } else {
                // Earlier channels may have thrown before this channel was visited.
                for (auto& ev : pending) ready.emplace_back(std::move(ev));
                pending.clear();
            }
        }

        void Deliver() override {
            usize consumed = 0;
            try {
                while (consumed < ready.size()) Invoke(ready[consumed++]);
            } catch (...) {
                ready.erase(ready.begin(), ready.begin() + static_cast<isize>(consumed));
                throw;
            }
            ready.clear();
        }

        void clear() override {
            pending.clear();
            ready.clear();
            queued_dirty = false;
        }
    };

    void RequireIdle() const {
        if (Dispatching()) throw std::logic_error("Cannot change an event barrier during dispatch");
    }

    template <class Event, class... Args> void emplace(Args&&... args) {
        auto& ch = GetChannel<Event>();
        ch.pending.emplace_back(std::forward<Args>(args)...);
        if (!ch.queued_dirty) {
            ch.queued_dirty = true;
            m_dirty_channels.push_back(&ch);
        }
        m_pending = true;
    }

    struct Owner {
        SubscriptionID id;
        IChannel* channel;
    };
    struct Lookup {
        const std::type_info* type{};
        IChannel* channel{};
    };

    // Channels are stable for the queue's lifetime. Colliding types fall back to the full index.
    template <class Event> Lookup& LookupSlot() noexcept {
        return m_recent[std::type_index(typeid(Event)).hash_code() % m_recent.size()];
    }

    template <class Event> Channel<Event>* FindChannel() noexcept {
        auto& entry = LookupSlot<Event>();
        if (entry.type != &typeid(Event)) {
            const auto it = m_channels.find(typeid(Event));
            entry = {&typeid(Event), it == m_channels.end() ? nullptr : it->second.get()};
        }
        return static_cast<Channel<Event>*>(entry.channel);
    }

    template <class Event> Channel<Event>& GetChannel() {
        if (auto* data = FindChannel<Event>()) return *data;
        auto created = std::make_unique<Channel<Event>>();
        auto& data = *created;
        m_channels.emplace(typeid(Event), std::move(created));
        LookupSlot<Event>() = {&typeid(Event), &data};
        return data;
    }

    template <class Event> SubscriptionID Attach(std::function<void(const Event&)> fn, Key key) {
        if (!fn || !m_next_id) return kInvalidSubscription;
        auto& ch = GetChannel<Event>();
        if (key.candidate) Disconnect<Event>(key);
        const auto id = m_next_id++;
        ch.slots.emplace_back(id, key, std::move(fn));
        try {
            m_owners.push_back({id, &ch});
        } catch (...) {
            ch.slots.pop_back();
            throw;
        }
        return id;
    }

    template <class Event> void Disconnect(Key key) {
        if (auto* ch = FindChannel<Event>()) {
            for (const auto& slot : ch->slots) {
                if (slot.id && slot.key == key) {
                    Unsubscribe(slot.id);
                    return;
                }
            }
        }
    }

    [[nodiscard]] const std::shared_ptr<EventQueue*>& EnsureLifetime() {
        if (!m_lifetime) m_lifetime = std::make_shared<EventQueue*>(this);
        return m_lifetime;
    }

    static constexpr usize kRecentChannelCacheSize = 8;
    // Dense storage preserves insertion order because channels live until the queue is destroyed.
    ankerl::unordered_dense::map<std::type_index, std::unique_ptr<IChannel>> m_channels;
    std::array<Lookup, kRecentChannelCacheSize> m_recent{};
    core::SmallVector<IChannel*, 8> m_dirty_channels{};
    // Monotonic IDs keep the lookup table sorted without work during publication.
    std::vector<Owner> m_owners;
    std::shared_ptr<EventQueue*> m_lifetime{};
    SubscriptionID m_next_id = 1;
    void Compact() noexcept;
    u32 m_depth{};
    bool m_retired{};
    bool m_pending{};

    friend class EventBus;
    friend class EventSubscription;
};

class EventSubscription {
public:
    EventSubscription() noexcept = default;
    ~EventSubscription() { Reset(); }
    EventSubscription(const EventSubscription&) = delete;
    EventSubscription& operator=(const EventSubscription&) = delete;

    EventSubscription(EventSubscription&& other) noexcept = default;
    EventSubscription& operator=(EventSubscription&& other) noexcept {
        if (this != &other) {
            Reset();
            m_owner = std::move(other.m_owner);
            m_id = other.m_id;
        }
        return *this;
    }

    void Reset() noexcept {
        if (auto owner = m_owner.lock(); owner && *owner) (*owner)->Unsubscribe(m_id);
        m_owner.reset();
    }

    [[nodiscard]] bool Active() const noexcept {
        auto owner = m_owner.lock();
        return owner && *owner && (*owner)->IsSubscribed(m_id);
    }

private:
    friend class EventBus;
    EventSubscription(EventQueue& queue, EventQueue::SubscriptionID id) : m_owner(queue.EnsureLifetime()), m_id(id) {}

    std::weak_ptr<EventQueue*> m_owner;
    EventQueue::SubscriptionID m_id{};
};

} // namespace sim
