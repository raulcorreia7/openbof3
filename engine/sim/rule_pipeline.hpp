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

namespace sim {
using namespace core;
using core::StrID;

enum class RuleStage : u8 {
    Before = 0,
    Resolve,
    After,
};

template <class Ctx> class RulePipeline {
public:
    using RuleFn = std::function<void(Ctx&, bool& cancelled)>;

    // Native rules use the empty owner; mod-scoped rules are keyed by (owner, id).
    void AddRule(StrID id, RuleStage stage, i32 priority, RuleFn fn) {
        AddRule(StrID{}, id, stage, priority, std::move(fn));
    }

    void AddRule(StrID owner, StrID id, RuleStage stage, i32 priority, RuleFn fn) {
        if (m_dispatch_depth != 0) {
            throw std::logic_error("RulePipeline: cannot add rules while dispatching");
        }
        if (id.empty()) throw std::invalid_argument("RulePipeline: rule id must be non-empty");
        if (stage != RuleStage::Before && stage != RuleStage::Resolve && stage != RuleStage::After) {
            throw std::invalid_argument("RulePipeline: invalid rule stage");
        }
        if (!fn) throw std::invalid_argument("RulePipeline: rule function must be non-empty");

        const auto it = FindRule(owner, id);
        if (it != m_rules.end()) {
            it->stage = stage;
            it->priority = priority;
            it->fn = std::move(fn);
        } else {
            m_rules.push_back(Entry{owner, id, stage, priority, std::move(fn)});
        }
        m_dirty = true;
    }

    bool RemoveRule(StrID id) { return RemoveRule(StrID{}, id); }

    [[nodiscard]] bool Dispatching() const noexcept { return m_dispatch_depth != 0; }

    bool RemoveRule(StrID owner, StrID id) {
        if (m_dispatch_depth != 0) {
            throw std::logic_error("RulePipeline: cannot remove rules while dispatching");
        }
        return DetachRule(owner, id);
    }

    // Teardown can occur inside an earlier callback. Keep executing functions alive until return.
    bool DetachRule(StrID owner, StrID id) noexcept {
        if (id.empty()) return false;
        const auto it = FindRule(owner, id);
        if (it == m_rules.end() || !it->active) return false;
        if (Dispatching()) {
            it->active = false;
            ++m_retired;
        } else {
            m_rules.erase(it);
        }
        return true;
    }

    // Executes Before -> Resolve -> After in deterministic (stage, priority, owner, id) order.
    // Cancellation is sticky: once set, After rules still run and observe it but cannot clear it.
    // Returns false if cancelled during Before/Resolve; true if completed normally.
    bool Execute(Ctx& ctx) {
        if (m_dirty) {
            std::sort(m_rules.begin(), m_rules.end(), [](const Entry& a, const Entry& b) {
                if (a.stage != b.stage) return static_cast<u8>(a.stage) < static_cast<u8>(b.stage);
                if (a.priority != b.priority) return a.priority < b.priority;
                if (a.owner != b.owner) return a.owner < b.owner;
                return a.id < b.id;
            });
            m_dirty = false;
        }

        struct DispatchGuard {
            RulePipeline& pipeline;
            ~DispatchGuard() {
                if (--pipeline.m_dispatch_depth == 0 && pipeline.m_retired != 0) {
                    std::erase_if(pipeline.m_rules, [](const Entry& entry) { return !entry.active; });
                    pipeline.m_retired = 0;
                }
            }
        } guard{*this};
        ++m_dispatch_depth;

        bool cancelled = false;
        for (const Entry& entry : m_rules) {
            if (!entry.active || (cancelled && entry.stage != RuleStage::After)) {
                continue;
            }
            bool propagated = cancelled;
            entry.fn(ctx, propagated);
            if (propagated) cancelled = true;
        }
        return !cancelled;
    }

    [[nodiscard]] usize size() const noexcept { return m_rules.size() - m_retired; }

private:
    struct Entry {
        StrID owner{};
        StrID id{};
        RuleStage stage = RuleStage::Resolve;
        i32 priority = 0;
        RuleFn fn;
        bool active = true;
    };

    [[nodiscard]] auto FindRule(StrID owner, StrID id) {
        return std::find_if(m_rules.begin(), m_rules.end(),
                            [owner, id](const Entry& e) { return e.owner == owner && e.id == id; });
    }

    std::vector<Entry> m_rules;
    usize m_dispatch_depth = 0;
    usize m_retired = 0;
    bool m_dirty = false;
};

class RulePipelineRegistry {
public:
    RulePipelineRegistry() = default;

    template <class Ctx> RulePipeline<Ctx>& GetOrCreate(StrID pipeline_id) {
        auto* pipe = TryGetOrCreate<Ctx>(pipeline_id);
        if (!pipe) throw std::invalid_argument("Rule pipeline requires a nonempty ID and a consistent context type");
        return *pipe;
    }

    template <class Ctx> [[nodiscard]] RulePipeline<Ctx>* find(StrID pipeline_id) noexcept {
        const auto it = m_pipelines.find(pipeline_id);
        if (it == m_pipelines.end() || it->second->type != typeid(Ctx)) return nullptr;
        return &static_cast<Holder<Ctx>*>(it->second.get())->pipeline;
    }

    template <class Ctx> void EraseEmpty(StrID pipeline_id) {
        const auto* pipeline = find<Ctx>(pipeline_id);
        if (pipeline && !pipeline->dispatching() && pipeline->size() == 0) m_pipelines.erase(pipeline_id);
    }

    template <class Ctx> [[nodiscard]] bool Accepts(StrID id) const noexcept {
        if (id.empty()) return false;
        const auto it = m_pipelines.find(id);
        return it == m_pipelines.end() || it->second->type == typeid(Ctx);
    }

    template <class Ctx> [[nodiscard]] RulePipeline<Ctx>* TryGetOrCreate(StrID pipeline_id) {
        if (pipeline_id.empty()) return nullptr;
        if (m_pipelines.contains(pipeline_id)) return find<Ctx>(pipeline_id);
        return CreatePipeline<Ctx>(pipeline_id);
    }

    [[nodiscard]] bool Dispatching() const noexcept {
        for (const auto& entry : m_pipelines) {
            if (entry.second->Dispatching()) return true;
        }
        return false;
    }

    void clear() {
        if (Dispatching()) {
            throw std::logic_error("RulePipelineRegistry: cannot clear while a pipeline is dispatching");
        }
        m_pipelines.clear();
    }

private:
    struct IHolder {
        explicit IHolder(std::type_index type) noexcept : type(type) {}
        virtual ~IHolder() = default;
        virtual bool Dispatching() const noexcept = 0;
        std::type_index type;
    };

    template <class Ctx> struct Holder final : IHolder {
        Holder() noexcept : IHolder(typeid(Ctx)) {}
        [[nodiscard]] bool Dispatching() const noexcept override { return pipeline.Dispatching(); }
        RulePipeline<Ctx> pipeline;
    };

    template <class Ctx> RulePipeline<Ctx>* CreatePipeline(StrID pipeline_id) {
        auto holder = std::make_unique<Holder<Ctx>>();
        auto* raw = &holder->pipeline;
        m_pipelines.emplace(pipeline_id, std::move(holder));
        return raw;
    }

    ankerl::unordered_dense::map<StrID, std::unique_ptr<IHolder>> m_pipelines;
};

} // namespace sim
