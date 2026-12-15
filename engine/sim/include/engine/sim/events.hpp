#pragma once

// Three-tier simulation event architecture:
//   Tier 1: Double-buffered EventQueue + entt::dispatcher flushed strictly at deterministic phase barriers.
//   Tier 2: Priority-ordered RulePipeline<Ctx> (Before / Resolve / After with cancel/override) + RulePipelineRegistry.
//   Tier 3: ConnectionGroup wrapping entt::scoped_connection for clean subsystem/DLL unload.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <entt/signal/dispatcher.hpp>
#include <entt/signal/sigh.hpp>
#include <functional>
#include <memory>
#include <typeindex>
#include <vector>

namespace engine::sim {

using namespace engine::types;
using engine::core::StrId;

// Tier 1: Double-buffered deferred event queue + entt::dispatcher.
class EventQueue {
public:
    EventQueue() = default;
    EventQueue(const EventQueue&) = delete;
    EventQueue& operator=(const EventQueue&) = delete;

    template <class Event> void subscribe(std::function<void(const Event&)> handler) {
        auto& ch = channel<Event>();
        ch.handlers.push_back(std::move(handler));
    }

    template <class Event> void enqueue(Event event) {
        auto& ch = channel<Event>();
        ch.write_buf.push_back(std::move(event));
    }

    // Pre-reserves both ping-pong buffers so steady-state enqueue/flush incurs zero heap allocations.
    template <class Event> void reserve(usize capacity) {
        auto& ch = channel<Event>();
        ch.write_buf.reserve(capacity);
        ch.read_buf.reserve(capacity);
    }

    [[nodiscard]] entt::dispatcher& dispatcher() noexcept { return dispatcher_; }
    [[nodiscard]] const entt::dispatcher& dispatcher() const noexcept { return dispatcher_; }

    // Swaps write/read buffers first, then invokes handlers so re-entrant enqueues defer to the next barrier.
    void flush();

    void clear();

private:
    struct IChannel {
        virtual ~IChannel() = default;
        virtual void swap_buffers() = 0;
        virtual void dispatch_read_buffer() = 0;
        virtual void clear() = 0;
    };

    template <class Event> struct TypedChannel final : IChannel {
        std::vector<Event> write_buf;
        std::vector<Event> read_buf;
        std::vector<std::function<void(const Event&)>> handlers;

        void swap_buffers() override {
            read_buf.clear();
            read_buf.swap(write_buf);
        }

        void dispatch_read_buffer() override {
            for (const Event& ev : read_buf) {
                // Copy handler count snapshot in case a handler subscribes during flush.
                const usize n = handlers.size();
                for (usize i = 0; i < n; ++i) {
                    handlers[i](ev);
                }
            }
            read_buf.clear();
        }

        void clear() override {
            write_buf.clear();
            read_buf.clear();
        }
    };

    template <class Event> TypedChannel<Event>& channel() {
        const std::type_index key{typeid(Event)};
        auto it = channels_.find(key);
        if (it == channels_.end()) {
            auto ch = std::make_unique<TypedChannel<Event>>();
            auto* raw = ch.get();
            channels_.emplace(key, std::move(ch));
            channel_order_.push_back(raw);
            return *raw;
        }
        return *static_cast<TypedChannel<Event>*>(it->second.get());
    }

    entt::dispatcher dispatcher_{};
    ankerl::unordered_dense::map<std::type_index, std::unique_ptr<IChannel>> channels_;
    std::vector<IChannel*> channel_order_;
};

// Tier 2: Priority-ordered rule pipeline (Before -> Resolve -> After) with cancel/override.
enum class RuleStage : u8 {
    Before = 0,
    Resolve,
    After,
};

template <class Ctx> class RulePipeline {
public:
    using RuleFn = std::function<void(Ctx&, bool& cancelled)>;

    void add_rule(StrId id, RuleStage stage, i32 priority, RuleFn fn) {
        remove_rule(id);
        rules_.push_back(Entry{id, stage, priority, std::move(fn)});
        dirty_ = true;
    }

    bool remove_rule(StrId id) {
        const auto it = std::find_if(rules_.begin(), rules_.end(), [id](const Entry& e) { return e.id == id; });
        if (it == rules_.end()) return false;
        rules_.erase(it);
        return true;
    }

    // Executes Before -> Resolve -> After in deterministic (stage, priority, id) order.
    // Returns false if cancelled during Before/Resolve; true if completed normally.
    bool execute(Ctx& ctx) {
        if (dirty_) {
            std::sort(rules_.begin(), rules_.end(), [](const Entry& a, const Entry& b) {
                if (a.stage != b.stage) return static_cast<u8>(a.stage) < static_cast<u8>(b.stage);
                if (a.priority != b.priority) return a.priority < b.priority;
                return a.id < b.id;
            });
            dirty_ = false;
        }

        bool cancelled = false;
        for (const Entry& entry : rules_) {
            if (cancelled && entry.stage != RuleStage::After) {
                continue;
            }
            entry.fn(ctx, cancelled);
        }
        return !cancelled;
    }

    [[nodiscard]] usize size() const noexcept { return rules_.size(); }

private:
    struct Entry {
        StrId id{};
        RuleStage stage = RuleStage::Resolve;
        i32 priority = 0;
        RuleFn fn;
    };

    std::vector<Entry> rules_;
    bool dirty_ = false;
};

class RulePipelineRegistry {
public:
    RulePipelineRegistry() = default;

    template <class Ctx> RulePipeline<Ctx>& get_or_create(StrId pipeline_id) {
        auto it = pipelines_.find(pipeline_id);
        if (it == pipelines_.end()) {
            auto holder = std::make_unique<Holder<Ctx>>();
            auto* raw = &holder->pipeline;
            pipelines_.emplace(pipeline_id, std::move(holder));
            return *raw;
        }
        return static_cast<Holder<Ctx>*>(it->second.get())->pipeline;
    }

    void clear() { pipelines_.clear(); }

private:
    struct IHolder {
        virtual ~IHolder() = default;
    };

    template <class Ctx> struct Holder final : IHolder {
        RulePipeline<Ctx> pipeline;
    };

    ankerl::unordered_dense::map<StrId, std::unique_ptr<IHolder>> pipelines_;
};

// Tier 3: Scoped observer connection group for clean subsystem / shared-library teardown.
class ConnectionGroup {
public:
    ConnectionGroup() = default;
    ~ConnectionGroup() = default;

    ConnectionGroup(const ConnectionGroup&) = delete;
    ConnectionGroup& operator=(const ConnectionGroup&) = delete;
    ConnectionGroup(ConnectionGroup&&) noexcept = default;
    ConnectionGroup& operator=(ConnectionGroup&&) noexcept = default;

    void add(entt::scoped_connection conn);
    void disconnect_all() noexcept;
    [[nodiscard]] usize size() const noexcept { return connections_.size(); }
    [[nodiscard]] bool empty() const noexcept { return connections_.empty(); }

private:
    std::vector<entt::scoped_connection> connections_;
};

} // namespace engine::sim
