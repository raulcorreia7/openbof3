#pragma once

#include <engine/core/strings.hpp>
#include <engine/sim/event_queue.hpp>

#include <functional>
#include <utility>
#include <vector>

namespace sim {

using core::byte;
using core::f64;
using core::Opt;
using core::Str;
using core::StrView;
using core::u64;
using core::usize;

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
    [[nodiscard]] usize size() const noexcept { return m_event_subscriptions.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_event_subscriptions.empty(); }

private:
    std::vector<EventSubscription> m_event_subscriptions;
};

// Built-in cross-subsystem lifecycle events dispatched on EventBus.
struct FrameBeginEvent {
    u64 frame_index = 0;
    f64 dt = 0.0;
};

struct FrameEndEvent {
    u64 frame_index = 0;
    usize frame_arena_used = 0;
};

struct RenderExtractEvent {
    f64 alpha = 1.0;
};

struct SceneResetEvent {
    Str scene_name;
    u64 generation = 0;
    bool decommitted = false;
};

struct GameModuleLoadedEvent {
    Str game_id;
    u64 generation = 0;
    bool is_reload = false;
};

struct GameModuleUnloadingEvent {
    Str game_id;
    u64 generation = 0;
    bool is_reload = false;
};

struct ScriptReloadedEvent {
    Str mod_id;
    u64 generation = 0;
    bool succeeded = false;
    Str error;
};

// Engine-internal envelope carrying flat C ABI POD boundary events across GameHost.
// Never passed directly across the DLL boundary; GameHost marshals raw POD bytes at the C ABI seam.
struct PodBoundaryEvent {
    u64 type_id = 0;
    std::vector<byte> payload;
};

class EventBus {
public:
    EventBus() : m_owned(std::in_place), m_queue(*m_owned) {}
    explicit EventBus(EventQueue& queue) noexcept : m_queue(queue) {}
    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    [[nodiscard]] EventQueue& Queue() noexcept { return m_queue; }
    [[nodiscard]] const EventQueue& Queue() const noexcept { return m_queue; }

    template <class Event, auto Candidate, class Type> [[nodiscard]] EventSubscription Connect(Type& instance) {
        const auto id = m_queue.Attach<Event>([&instance](const Event& ev) { std::invoke(Candidate, instance, ev); },
                                              {&kTag<Candidate>, &instance});
        return {m_queue, id};
    }

    template <class Event, auto Candidate> [[nodiscard]] EventSubscription Connect() {
        const auto id =
            m_queue.Attach<Event>([](const Event& ev) { std::invoke(Candidate, ev); }, {&kTag<Candidate>, nullptr});
        return {m_queue, id};
    }

    template <class Event, auto Candidate, class Type> void Disconnect(Type& instance) {
        m_queue.Disconnect<Event>({&kTag<Candidate>, &instance});
    }

    template <class Event, auto Candidate> void Disconnect() { m_queue.Disconnect<Event>({&kTag<Candidate>, nullptr}); }

    template <class Event, auto Candidate, class Type> void ConnectScoped(ConnectionGroup& group, Type& instance) {
        group.Add(Connect<Event, Candidate>(instance));
    }

    template <class Event> [[nodiscard]] EventSubscription Subscribe(std::function<void(const Event&)> fn) {
        return {m_queue, m_queue.Subscribe<Event>(std::move(fn))};
    }

    template <class Event, class... Args> void Emit(Args&&... args) {
        m_queue.emplace<Event>(std::forward<Args>(args)...);
    }

    template <class Event> void reserve(usize capacity) { m_queue.reserve<Event>(capacity); }
    template <class Event, class... Args> void Trigger(Args&&... args) {
        m_queue.Trigger<Event>(std::forward<Args>(args)...);
    }

    template <class Event> void FlushType() { m_queue.FlushType<Event>(); }
    void Flush() { m_queue.Flush(); }
    void clear() { m_queue.clear(); }

private:
    template <auto Candidate> static constexpr char kTag{};
    Opt<EventQueue> m_owned;
    EventQueue& m_queue;
};

} // namespace sim
