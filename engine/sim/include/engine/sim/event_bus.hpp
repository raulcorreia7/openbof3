#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/connection_group.hpp>

#include <functional>
#include <utility>
#include <vector>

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

class EventBus {
public:
    EventBus() : owned_(std::in_place), queue_(*owned_) {}
    explicit EventBus(EventQueue& queue) noexcept : queue_(queue) {}
    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    [[nodiscard]] EventQueue& queue() noexcept { return queue_; }
    [[nodiscard]] const EventQueue& queue() const noexcept { return queue_; }

    template <class Event, auto Candidate, class Type> [[nodiscard]] EventSubscription connect(Type& instance) {
        const auto id = queue_.attach<Event>([&instance](const Event& ev) { std::invoke(Candidate, instance, ev); },
                                             {&tag<Candidate>, &instance});
        return {queue_, id};
    }

    template <class Event, auto Candidate> [[nodiscard]] EventSubscription connect() {
        const auto id =
            queue_.attach<Event>([](const Event& ev) { std::invoke(Candidate, ev); }, {&tag<Candidate>, nullptr});
        return {queue_, id};
    }

    template <class Event, auto Candidate, class Type> void disconnect(Type& instance) {
        queue_.disconnect<Event>({&tag<Candidate>, &instance});
    }

    template <class Event, auto Candidate> void disconnect() { queue_.disconnect<Event>({&tag<Candidate>, nullptr}); }

    template <class Event, auto Candidate, class Type> void connect_scoped(ConnectionGroup& group, Type& instance) {
        group.add(connect<Event, Candidate>(instance));
    }

    template <class Event> [[nodiscard]] EventSubscription subscribe(std::function<void(const Event&)> fn) {
        return {queue_, queue_.subscribe<Event>(std::move(fn))};
    }

    template <class Event, class... Args> void emit(Args&&... args) {
        queue_.emplace<Event>(std::forward<Args>(args)...);
    }

    template <class Event> void reserve(usize capacity) { queue_.reserve<Event>(capacity); }
    template <class Event, class... Args> void trigger(Args&&... args) {
        queue_.trigger<Event>(std::forward<Args>(args)...);
    }

    template <class Event> void flush_type() { queue_.flush_type<Event>(); }
    void flush() { queue_.flush(); }
    void clear() { queue_.clear(); }

private:
    template <auto Candidate> static constexpr char tag{};
    Opt<EventQueue> owned_;
    EventQueue& queue_;
};

} // namespace engine::sim
