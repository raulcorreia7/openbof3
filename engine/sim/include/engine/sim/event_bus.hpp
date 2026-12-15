#pragma once

// Typed entt::dispatcher event bus exposed across engine subsystems and game modules.
// Supports both zero-allocation member/free-function connections (entt::scoped_connection / ConnectionGroup)
// and RAII callable subscriptions (EventSubscription), plus immediate trigger() and deferred emit()/flush().

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/events.hpp>

#include <entt/signal/dispatcher.hpp>
#include <functional>
#include <memory>
#include <utility>

namespace engine::sim {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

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

namespace detail {

struct IEventSubscriptionNode {
    virtual ~IEventSubscriptionNode() = default;
    virtual void disconnect() noexcept = 0;
};

} // namespace detail

// RAII handle for lambda/functor EventBus subscriptions. Disconnects cleanly on destruction
// and safely no-ops if the owning EventBus has already been destroyed.
class EventSubscription {
public:
    EventSubscription() noexcept = default;
    EventSubscription(std::shared_ptr<detail::IEventSubscriptionNode> node, std::weak_ptr<bool> bus_alive) noexcept
        : node_(std::move(node)), bus_alive_(std::move(bus_alive)) {}

    ~EventSubscription() noexcept { reset(); }

    EventSubscription(const EventSubscription&) = delete;
    EventSubscription& operator=(const EventSubscription&) = delete;

    EventSubscription(EventSubscription&& other) noexcept
        : node_(std::exchange(other.node_, nullptr)), bus_alive_(std::move(other.bus_alive_)) {}

    EventSubscription& operator=(EventSubscription&& other) noexcept {
        if (this != &other) {
            reset();
            node_ = std::exchange(other.node_, nullptr);
            bus_alive_ = std::move(other.bus_alive_);
        }
        return *this;
    }

    void reset() noexcept {
        if (node_ != nullptr) {
            if (!bus_alive_.expired()) {
                node_->disconnect();
            }
            node_.reset();
        }
        bus_alive_.reset();
    }

    [[nodiscard]] bool active() const noexcept { return node_ != nullptr && !bus_alive_.expired(); }

private:
    std::shared_ptr<detail::IEventSubscriptionNode> node_;
    std::weak_ptr<bool> bus_alive_;
};

class EventBus {
public:
    EventBus() : owned_dispatcher_(std::in_place), dispatcher_(&(*owned_dispatcher_)) {}

    explicit EventBus(entt::dispatcher& external) noexcept : dispatcher_(&external) {}

    ~EventBus() noexcept { alive_.reset(); }

    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    // Zero-allocation member-function listener directly on entt::dispatcher.
    template <class Event, auto Candidate, class Type> entt::connection connect(Type& instance) {
        return dispatcher_->sink<Event>().template connect<Candidate>(instance);
    }

    // Zero-allocation free-function listener directly on entt::dispatcher.
    template <class Event, auto Candidate> entt::connection connect() {
        return dispatcher_->sink<Event>().template connect<Candidate>();
    }

    template <class Event, auto Candidate, class Type> void disconnect(Type& instance) {
        dispatcher_->sink<Event>().template disconnect<Candidate>(instance);
    }

    // Tracks the connection inside a ConnectionGroup for clean subsystem or DLL unload.
    template <class Event, auto Candidate, class Type> void connect_scoped(ConnectionGroup& group, Type& instance) {
        group.add(entt::scoped_connection{dispatcher_->sink<Event>().template connect<Candidate>(instance)});
    }

    // RAII callable subscription (ideal for lambdas across subsystems).
    template <class Event> [[nodiscard]] EventSubscription subscribe(std::function<void(const Event&)> handler) {
        struct Node final : detail::IEventSubscriptionNode {
            entt::dispatcher* disp = nullptr;
            std::function<void(const Event&)> fn;
            bool connected = false;

            void on_event(const Event& ev) {
                if (fn) fn(ev);
            }

            void disconnect() noexcept override {
                if (connected && disp != nullptr) {
                    disp->sink<Event>().template disconnect<&Node::on_event>(*this);
                    connected = false;
                }
            }
        };

        auto node = std::make_shared<Node>();
        node->disp = dispatcher_;
        node->fn = std::move(handler);
        dispatcher_->sink<Event>().template connect<&Node::on_event>(*node);
        node->connected = true;
        return EventSubscription{std::move(node), alive_};
    }

    // Deferred enqueue: delivered on the next flush() or SimPhase barrier.
    template <class Event, class... Args> void emit(Args&&... args) {
        dispatcher_->enqueue<Event>(std::forward<Args>(args)...);
    }

    // Synchronous immediate dispatch to all listeners of Event.
    template <class Event, class... Args> void trigger(Args&&... args) {
        dispatcher_->trigger<Event>(std::forward<Args>(args)...);
    }

    template <class Event> void flush_type() { dispatcher_->update<Event>(); }

    void flush() { dispatcher_->update(); }

    void clear() { dispatcher_->clear(); }

    [[nodiscard]] entt::dispatcher& raw() noexcept { return *dispatcher_; }
    [[nodiscard]] const entt::dispatcher& raw() const noexcept { return *dispatcher_; }

private:
    Opt<entt::dispatcher> owned_dispatcher_;
    entt::dispatcher* dispatcher_ = nullptr;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace engine::sim
