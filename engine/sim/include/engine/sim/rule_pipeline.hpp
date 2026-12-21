#pragma once

#include <engine/core/strings.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <functional>
#include <memory>
#include <stdexcept>
#include <typeindex>
#include <utility>
#include <vector>

namespace engine::sim {
using namespace engine::types;
using engine::core::StrId;

enum class RuleStage : u8 {
    Before = 0,
    Resolve,
    After,
};

template <class Ctx> class RulePipeline {
public:
    using RuleFn = std::function<void(Ctx&, bool& cancelled)>;

    // Native rules use the empty owner; mod-scoped rules are keyed by (owner, id).
    void add_rule(StrId id, RuleStage stage, i32 priority, RuleFn fn) {
        add_rule(StrId{}, id, stage, priority, std::move(fn));
    }

    void add_rule(StrId owner, StrId id, RuleStage stage, i32 priority, RuleFn fn) {
        if (dispatch_depth_ != 0) {
            throw std::logic_error("RulePipeline: cannot add rules while dispatching");
        }
        if (id.empty()) throw std::invalid_argument("RulePipeline: rule id must be non-empty");
        if (stage != RuleStage::Before && stage != RuleStage::Resolve && stage != RuleStage::After) {
            throw std::invalid_argument("RulePipeline: invalid rule stage");
        }
        if (!fn) throw std::invalid_argument("RulePipeline: rule function must be non-empty");

        const auto it = find_rule(owner, id);
        if (it != rules_.end()) {
            it->stage = stage;
            it->priority = priority;
            it->fn = std::move(fn);
        } else {
            rules_.push_back(Entry{owner, id, stage, priority, std::move(fn)});
        }
        dirty_ = true;
    }

    bool remove_rule(StrId id) { return remove_rule(StrId{}, id); }

    [[nodiscard]] bool dispatching() const noexcept { return dispatch_depth_ != 0; }

    bool remove_rule(StrId owner, StrId id) {
        if (dispatch_depth_ != 0) {
            throw std::logic_error("RulePipeline: cannot remove rules while dispatching");
        }
        return detach_rule(owner, id);
    }

    // Teardown can occur inside an earlier callback. Keep executing functions alive until return.
    bool detach_rule(StrId owner, StrId id) noexcept {
        if (id.empty()) return false;
        const auto it = find_rule(owner, id);
        if (it == rules_.end() || !it->active) return false;
        if (dispatching()) {
            it->active = false;
            ++retired_;
        } else {
            rules_.erase(it);
        }
        return true;
    }

    // Executes Before -> Resolve -> After in deterministic (stage, priority, owner, id) order.
    // Cancellation is sticky: once set, After rules still run and observe it but cannot clear it.
    // Returns false if cancelled during Before/Resolve; true if completed normally.
    bool execute(Ctx& ctx) {
        if (dirty_) {
            std::sort(rules_.begin(), rules_.end(), [](const Entry& a, const Entry& b) {
                if (a.stage != b.stage) return static_cast<u8>(a.stage) < static_cast<u8>(b.stage);
                if (a.priority != b.priority) return a.priority < b.priority;
                if (a.owner != b.owner) return a.owner < b.owner;
                return a.id < b.id;
            });
            dirty_ = false;
        }

        struct DispatchGuard {
            RulePipeline& pipeline;
            ~DispatchGuard() {
                if (--pipeline.dispatch_depth_ == 0 && pipeline.retired_ != 0) {
                    std::erase_if(pipeline.rules_, [](const Entry& entry) { return !entry.active; });
                    pipeline.retired_ = 0;
                }
            }
        } guard{*this};
        ++dispatch_depth_;

        bool cancelled = false;
        for (const Entry& entry : rules_) {
            if (!entry.active || (cancelled && entry.stage != RuleStage::After)) {
                continue;
            }
            bool propagated = cancelled;
            entry.fn(ctx, propagated);
            if (propagated) cancelled = true;
        }
        return !cancelled;
    }

    [[nodiscard]] usize size() const noexcept { return rules_.size() - retired_; }

private:
    struct Entry {
        StrId owner{};
        StrId id{};
        RuleStage stage = RuleStage::Resolve;
        i32 priority = 0;
        RuleFn fn;
        bool active = true;
    };

    [[nodiscard]] auto find_rule(StrId owner, StrId id) {
        return std::find_if(rules_.begin(), rules_.end(),
                            [owner, id](const Entry& e) { return e.owner == owner && e.id == id; });
    }

    std::vector<Entry> rules_;
    usize dispatch_depth_ = 0;
    usize retired_ = 0;
    bool dirty_ = false;
};

class RulePipelineRegistry {
public:
    RulePipelineRegistry() = default;

    template <class Ctx> RulePipeline<Ctx>& get_or_create(StrId pipeline_id) {
        auto* pipe = try_get_or_create<Ctx>(pipeline_id);
        if (!pipe) throw std::invalid_argument("Rule pipeline requires a nonempty ID and a consistent context type");
        return *pipe;
    }

    template <class Ctx> [[nodiscard]] RulePipeline<Ctx>* find(StrId pipeline_id) noexcept {
        const auto it = pipelines_.find(pipeline_id);
        if (it == pipelines_.end() || it->second->type != typeid(Ctx)) return nullptr;
        return &static_cast<Holder<Ctx>*>(it->second.get())->pipeline;
    }

    template <class Ctx> void erase_empty(StrId pipeline_id) {
        const auto* pipeline = find<Ctx>(pipeline_id);
        if (pipeline && !pipeline->dispatching() && pipeline->size() == 0) pipelines_.erase(pipeline_id);
    }

    template <class Ctx> [[nodiscard]] bool accepts(StrId id) const noexcept {
        if (id.empty()) return false;
        const auto it = pipelines_.find(id);
        return it == pipelines_.end() || it->second->type == typeid(Ctx);
    }

    template <class Ctx> [[nodiscard]] RulePipeline<Ctx>* try_get_or_create(StrId pipeline_id) {
        if (pipeline_id.empty()) return nullptr;
        if (pipelines_.contains(pipeline_id)) return find<Ctx>(pipeline_id);
        return create_pipeline<Ctx>(pipeline_id);
    }

    [[nodiscard]] bool dispatching() const noexcept {
        for (const auto& entry : pipelines_) {
            if (entry.second->dispatching()) return true;
        }
        return false;
    }

    void clear() {
        if (dispatching()) {
            throw std::logic_error("RulePipelineRegistry: cannot clear while a pipeline is dispatching");
        }
        pipelines_.clear();
    }

private:
    struct IHolder {
        explicit IHolder(std::type_index type_) noexcept : type(type_) {}
        virtual ~IHolder() = default;
        virtual bool dispatching() const noexcept = 0;
        std::type_index type;
    };

    template <class Ctx> struct Holder final : IHolder {
        Holder() noexcept : IHolder(typeid(Ctx)) {}
        [[nodiscard]] bool dispatching() const noexcept override { return pipeline.dispatching(); }
        RulePipeline<Ctx> pipeline;
    };

    template <class Ctx> RulePipeline<Ctx>* create_pipeline(StrId pipeline_id) {
        auto holder = std::make_unique<Holder<Ctx>>();
        auto* raw = &holder->pipeline;
        pipelines_.emplace(pipeline_id, std::move(holder));
        return raw;
    }

    ankerl::unordered_dense::map<StrId, std::unique_ptr<IHolder>> pipelines_;
};

} // namespace engine::sim
